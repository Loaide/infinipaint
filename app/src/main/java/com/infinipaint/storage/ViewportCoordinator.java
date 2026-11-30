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
    // Continuation starts only after a verified capacity refusal.
    private volatile Task orderedTask;
    // Protected by this monitor. A potential margin is merely a reason not
    // to discard useful work; only installed native coverage can satisfy it.
    private Intent trailing;
    private boolean staged;
    boolean orderedWork(){return orderedTask!=null;}
    private static boolean compatible(Intent a,Intent b){
        return a.doc.equals(b.doc)&&a.revision==b.revision&&a.scene==b.scene&&a.context==b.context&&a.width==b.width&&a.height==b.height;
    }
    private static boolean sameMapping(Intent a,Intent b){
        return compatible(a,b)&&(float)a.x==(float)b.x&&(float)a.y==(float)b.y&&(float)a.zoom==(float)b.zoom;
    }
    private static boolean potentialMargin(Intent a,Intent b){
        if(!compatible(a,b))return false;
        double dx=(a.maxX()-a.minX())*.25,dy=(a.maxY()-a.minY())*.25;
        return b.minX()>=a.minX()-dx&&b.minY()>=a.minY()-dy&&b.maxX()<=a.maxX()+dx&&b.maxY()<=a.maxY()+dy;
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
    private void clearLocked(){latest=null;orderedTask=null;trailing=null;staged=false;}
    private void startLocked(Intent intent){
        long serial=SpanPort.exchangeRequest(intent.doc.getMostSignificantBits(),intent.doc.getLeastSignificantBits(),
                intent.revision,intent.scene,intent.camera,intent.context,intent.x,intent.y,intent.zoom,intent.width,intent.height);
        if(serial==0)throw new IllegalStateException("Viewport ticket exhausted or invalid");
        clearLocked();latest=new Task(intent,serial);
    }
    private int adoptLocked(Intent intent){
        return prefetch?SpanPort.exchangeAdoptCovered(intent.doc.getMostSignificantBits(),intent.doc.getLeastSignificantBits(),
                intent.revision,intent.scene,intent.camera,intent.context,intent.x,intent.y,intent.zoom,intent.width,intent.height):SpanPort.UNCOVERED;
    }
    private void post(boolean dispatch) {
        if(!dispatch)return;
        try{worker.execute(this::runOne);}
        catch(RuntimeException|OutOfMemoryError error){
            synchronized(this){posted=false;clearLocked();SpanPort.exchangeCancel();}
            wake();failed.accept(error);
        }
    }
    void request(Intent intent) {request(intent,true);}
    /** With builds disabled, a moving dense camera may still hit installed
     * coverage (or the same in-flight mapping) before deferring a miss. */
    boolean request(Intent intent,boolean allowBuild) {
        Objects.requireNonNull(intent);boolean dispatch,needsFrame;
        synchronized(this){
            int covered=adoptLocked(intent);
            if(covered!=SpanPort.UNCOVERED){
                // The activity already requests the camera frame. Only an
                // invalidated ticket needs worker-side reclamation.
                clearLocked();
                dispatch=covered==SpanPort.COVERED_RETIRED&&reserveLocked();needsFrame=false;
            }else{
                // Pointer events that quantize to the same shader mapping
                // must not restart an in-flight composition.
                if(prefetch&&latest!=null){
                    if(sameMapping(latest.intent,intent)){trailing=null;return true;}
                    if(orderedTask!=latest&&potentialMargin(latest.intent,intent)){trailing=intent;return true;}
                }
                if(!allowBuild)return false;
                startLocked(intent);dispatch=reserveLocked();needsFrame=true;
            }
        }
        // Invalidate an obsolete in-progress upload even before storage is ready.
        if(needsFrame)wake();post(dispatch);return true;
    }
    void cancel() {
        boolean dispatch;
        synchronized(this){SpanPort.exchangeCancel();clearLocked();++creditEpoch;dispatch=reserveLocked();}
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
        Task task;long startCredit;boolean awaiting;
        synchronized(this){task=latest;startCredit=creditEpoch;awaiting=staged;}
        int result=SpanPort.OBSOLETE;Throwable failure=null;
        try {
            SpanPort.exchangeCollect();collect.run();
            if(task!=null&&latest==task) {
                result=SpanPort.exchangeAvailable(task.serial);
                if(result==SpanPort.READY&&!awaiting) {
                    var owner=Objects.requireNonNull(review.get(),"No span review lease");
                    if(orderedTask!=task){
                        try{result=owner.stageDemand(task.intent,task.serial,()->latest!=task,prefetch);}
                        catch(SpanPort.CapacityException capacity){
                            synchronized(this){
                                if(latest==task){
                                    // Ordered composition has no margin. Give
                                    // the newest compatible target first demand.
                                    if(trailing!=null)startLocked(trailing);
                                    else orderedTask=task;
                                }
                            }
                            result=latest==task?owner.stageOrderedSlice(task.intent,task.serial,()->latest!=task):SpanPort.OBSOLETE;
                        }
                    }else result=owner.stageOrderedSlice(task.intent,task.serial,()->latest!=task);
                }
            }
            if(result==SpanPort.INVALID)failure=new IllegalStateException("Invalid complete viewport");
        }catch(RuntimeException|OutOfMemoryError error){result=SpanPort.INVALID;failure=error;}
        boolean dispatch,notifyReady,notifyFailure;
        synchronized(this){
            boolean same=task!=null&&latest==task;
            notifyReady=same&&!awaiting&&(result==SpanPort.READY||result==SpanPort.MORE);
            if(same){
                if(awaiting&&result!=SpanPort.BUSY){
                    // GL has returned the complete claim. A speculative
                    // margin may have fallen back to exact (or failed to
                    // install); test actual proof before issuing the latest.
                    Intent target=trailing;clearLocked();
                    if(target!=null&&failure==null){
                        try{if(adoptLocked(target)==SpanPort.UNCOVERED)startLocked(target);}
                        catch(RuntimeException|OutOfMemoryError error){failure=error;}
                    }
                }else if(!awaiting&&result==SpanPort.READY&&prefetch)staged=true;
                else if(result!=SpanPort.BUSY&&result!=SpanPort.MORE){
                    if(failure!=null&&orderedTask==task)SpanPort.exchangeCancel();
                    clearLocked();
                }
            }
            notifyFailure=same&&failure!=null;
            posted=false;
            // One worker slice per callback gives canonical saves a chance to
            // run. A busy claim retries only on a newer intent or GL credit.
            dispatch=(creditEpoch!=startCredit || (latest!=null&&latest!=task))&&reserveLocked();
        }
        try{if(notifyReady)wake();if(notifyFailure)failed.accept(failure);}
        finally{post(dispatch);}
    }
}
