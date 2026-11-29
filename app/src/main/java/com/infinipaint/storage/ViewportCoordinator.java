package com.infinipaint.storage;

import java.util.Objects;
import java.util.UUID;
import java.util.concurrent.Executor;
import java.util.function.Consumer;
import java.util.function.Supplier;

/** Bounded latest-intent scheduler for the storage-backed scene. The executor
 * must enqueue asynchronously on the existing sole catalog worker. The caller
 * signals released upload credit from GL; no polling or extra thread is needed.
 * Used by the opt-in paged EditorStore route and by host review fixtures. */
final class ViewportCoordinator {
    record Intent(UUID doc,long revision,long scene,long camera,long context,
                  double x,double y,double zoom,int width,int height) {
        Intent {
            Objects.requireNonNull(doc);
            if((doc.getMostSignificantBits()==0&&doc.getLeastSignificantBits()==0)||revision<0||
                    scene<=0||camera<=0||context<=0||width<=0||height<=0||width>(1<<24)||height>(1<<24)||
                    !Float.isFinite((float)x)||!Float.isFinite((float)y)||Math.abs(x)>Float.MAX_VALUE||Math.abs(y)>Float.MAX_VALUE||
                    !(zoom>=.1&&zoom<=16)||!((float)x+width/(double)(float)zoom>(float)x)||
                    !((float)y+height/(double)(float)zoom>(float)y))
                throw new IllegalArgumentException("Invalid viewport intent");
        }
        double minX(){return (float)x;}
        double minY(){return (float)y;}
        double maxX(){return minX()+width/(double)(float)zoom;}
        double maxY(){return minY()+height/(double)(float)zoom;}
    }
    private record Task(Intent intent,long serial) {}
    private final Executor worker;
    private final Supplier<DocumentDatabase.SpanReview> review;
    // Callbacks must be thread-safe, nonblocking and not throw. wakeGl requests
    // an event-driven frame, including when a stale partial upload must retire.
    private final Runnable wakeGl;
    private final Consumer<Throwable> failed;
    private final Runnable collect;
    private final boolean prefetch;
    private volatile Task latest;
    // Worker-owned identity: continuation starts only after a verified capacity refusal.
    private volatile Task orderedTask;
    boolean orderedWork(){return orderedTask!=null;}
    private static boolean sameMapping(Intent a,Intent b){
        return a.doc.equals(b.doc)&&a.revision==b.revision&&a.scene==b.scene&&a.context==b.context&&a.width==b.width&&a.height==b.height&&
            (float)a.x==(float)b.x&&(float)a.y==(float)b.y&&(float)a.zoom==(float)b.zoom;
    }
    private boolean posted,wakePending;
    private long creditEpoch;
    ViewportCoordinator(Executor worker,Supplier<DocumentDatabase.SpanReview> review,
                        Runnable wakeGl,Consumer<Throwable> failed) {
        this(worker,review,wakeGl,failed,()->{});
    }
    ViewportCoordinator(Executor worker,Supplier<DocumentDatabase.SpanReview> review,Runnable wakeGl,Consumer<Throwable> failed,Runnable collect){
        this(worker,review,wakeGl,failed,collect,false);
    }
    ViewportCoordinator(Executor worker,Supplier<DocumentDatabase.SpanReview> review,Runnable wakeGl,Consumer<Throwable> failed,Runnable collect,boolean prefetch){
        this.prefetch=prefetch;
        this.worker=Objects.requireNonNull(worker);this.review=Objects.requireNonNull(review);
        this.collect=Objects.requireNonNull(collect);
        this.wakeGl=Objects.requireNonNull(wakeGl);this.failed=Objects.requireNonNull(failed);
    }
    private void wake() {
        synchronized(this){if(wakePending)return;wakePending=true;}
        wakeGl.run();
    }
    // GL calls at the START of a frame, before checking for ready geometry.
    // A publication arriving after this handshake requests the next frame.
    void frameStarted(){synchronized(this){wakePending=false;}}
    private boolean reserveLocked(){if(posted)return false;posted=true;return true;}
    private void post(boolean dispatch) {
        if(!dispatch)return;
        try{worker.execute(this::runOne);}
        catch(RuntimeException|OutOfMemoryError error){
            synchronized(this){posted=false;latest=null;SpanPort.exchangeCancel();}
            wake();failed.accept(error);
        }
    }
    void request(Intent intent) {
        Objects.requireNonNull(intent);boolean dispatch;
        synchronized(this){
            // Pointer events that quantize to the same shader mapping must
            // not restart an in-flight dense composition.
            if(prefetch&&latest!=null&&sameMapping(latest.intent,intent))return;
            if(prefetch&&SpanPort.exchangeReuse(intent.doc.getMostSignificantBits(),intent.doc.getLeastSignificantBits(),
                    intent.revision,intent.scene,intent.camera,intent.context,intent.x,intent.y,intent.zoom,intent.width,intent.height)){
                // Cancels obsolete work and schedules worker-only destruction.
                // GL can immediately render the target using installed coverage.
                latest=null;dispatch=reserveLocked();
            }else{
                long serial=SpanPort.exchangeRequest(intent.doc.getMostSignificantBits(),intent.doc.getLeastSignificantBits(),
                        intent.revision,intent.scene,intent.camera,intent.context,intent.x,intent.y,intent.zoom,intent.width,intent.height);
                if(serial==0)throw new IllegalStateException("Viewport ticket exhausted or invalid");
                latest=new Task(intent,serial);dispatch=reserveLocked();
            }
        }
        // Invalidate an obsolete in-progress upload even before storage is ready.
        wake();post(dispatch);
    }
    void cancel() {
        boolean dispatch;
        synchronized(this){SpanPort.exchangeCancel();latest=null;++creditEpoch;dispatch=reserveLocked();}
        wake();post(dispatch);
    }
    /** Called after a GL claim is retired, including on EGL loss or failure.
     * Schedule worker destruction even if there is no new viewport request. */
    void released() {
        boolean dispatch;
        synchronized(this){++creditEpoch;dispatch=reserveLocked();}
        post(dispatch);
    }
    private void runOne() {
        Task task;long startCredit;
        synchronized(this){task=latest;startCredit=creditEpoch;}
        int result=SpanPort.OBSOLETE;Throwable failure=null;
        try {
            SpanPort.exchangeCollect();collect.run();
            if(task!=null&&latest==task) {
                result=SpanPort.exchangeAvailable(task.serial);
                if(result==SpanPort.READY) {
                    var owner=Objects.requireNonNull(review.get(),"No span review lease");
                    if(orderedTask!=task){
                        orderedTask=null;
                        try{result=owner.stageViewport(task.intent,task.serial,()->latest!=task,prefetch);}
                        catch(SpanPort.CapacityException capacity){
                            if(latest!=task)result=SpanPort.OBSOLETE;
                            else {orderedTask=task;result=owner.stageOrderedSlice(task.intent,task.serial,()->latest!=task);}
                        }
                    }else result=owner.stageOrderedSlice(task.intent,task.serial,()->latest!=task);
                }
            }
            if(result==SpanPort.INVALID)failure=new IllegalStateException("Invalid complete viewport");
        }catch(RuntimeException|OutOfMemoryError error){result=SpanPort.INVALID;failure=error;}
        boolean dispatch,notifyReady,notifyFailure;
        synchronized(this){
            boolean same=task!=null&&latest==task;
            notifyReady=same&&(result==SpanPort.READY||result==SpanPort.MORE);
            notifyFailure=same&&failure!=null;
            if(same&&failure!=null&&orderedTask==task)SpanPort.exchangeCancel();
            if(same&&result!=SpanPort.BUSY&&result!=SpanPort.MORE)latest=null;
            if(orderedTask!=latest)orderedTask=null;
            posted=false;
            // One worker slice per callback gives canonical saves a chance to
            // run. A busy claim retries only on a newer intent or GL credit.
            dispatch=(creditEpoch!=startCredit || (latest!=null&&latest!=task))&&reserveLocked();
        }
        try{if(notifyReady)wake();if(notifyFailure)failed.accept(failure);}
        finally{post(dispatch);}
    }
}
