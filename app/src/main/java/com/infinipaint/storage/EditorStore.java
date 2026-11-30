package com.infinipaint.storage;

import android.app.ActivityManager;
import android.content.Context;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.Looper;
import com.infinipaint.demo.NativeBridge;
import com.infinipaint.demo.BuildConfig;
import java.io.File;
import java.util.UUID;

/** Process-scoped owner. UI signals work; only the HandlerThread opens SQLite or streams samples. */
public final class EditorStore {
    public interface Listener {void changed(); void redraw(); void restore(double x,double y,double zoom);}
    private static EditorStore instance;
    public static synchronized EditorStore get(Context context) {
        if(instance==null) instance=new EditorStore(context.getApplicationContext());
        return instance;
    }
    private final Handler main=new Handler(Looper.getMainLooper()), io;
    private final File path;
    private final android.content.SharedPreferences catalogState;
    private final long resident;
    private final File derived;
    private final ViewportCoordinator viewport;
    private PagedSession paged;
    private long scene,contextGeneration,cameraSerial;
    private int surfaceWidth,surfaceHeight;
    private volatile int frameStatus;
    private long requestedRevision=-1,requestedScene,requestedContext;
    private double requestedX,requestedY,requestedZoom;
    private int requestedWidth,requestedHeight;
    // Dense composition is expensive until certified vector LOD is available.
    // Coalesce the moving burst, cancel once, and issue the exact final camera
    // after a quiet interval or finger-up. Sparse covered navigation is unchanged.
    private boolean cameraDeferred;
    private volatile long deferredCameraMoves,settledCameraRequests;
    private final Runnable cameraTask=()->{if(cameraDeferred){++settledCameraRequests;requestViewport();}};
    public long[] navigationCounters(){return new long[]{deferredCameraMoves,settledCameraRequests};}
    public void navigationFinished(){if(cameraDeferred){++settledCameraRequests;requestViewport();}}
    // Main thread
    private Listener listener;
    private boolean busy, opening;
    private static final String OPEN_TAG="IP_DOC_OPEN";
    // Keep the last command outcome separate from autosave messages. Main-thread
    // status changes and worker phase updates must not erase a failed open.
    private volatile String openDiagnostic="not requested";
    private String openFailure;
    private long openSerial;
    public String openDiagnostic() {return openDiagnostic;}
    private void traceOpen(long serial,String phase) {
        openDiagnostic=serial+" "+phase;
        android.util.Log.i(OPEN_TAG,openDiagnostic);
    }
    private String message="Opening catalog";
    private double x,y,zoom=1;
    private long sequence;
    private UUID active;
    private UUID barrierDoc;
    private long barrierEdit,barrierView,viewDurable;
    private boolean navDirty;
    private static final class ViewWrite {
        final UUID doc;
        final long seq;
        final double x,y,z;
        ViewWrite(UUID doc,long seq,double x,double y,double z) {
            this.doc=doc;this.seq=seq;this.x=x;this.y=y;this.z=z;
        }
    }
    private ViewWrite latestView;
    private boolean viewPosted;
    // Shared flags protecting the number of pending callbacks, not the data path
    private boolean drainPosted,signal;
    // Worker only
    private DocumentDatabase db;
    private UUID current,token;
    private long tokenBase=-1;
    private int failures;
    private volatile long durable;
    private EditorStore(Context context) {
        path=new File(context.getNoBackupFilesDir(),"documents-v1.sqlite");
        catalogState=context.getSharedPreferences("document-catalog-state",Context.MODE_PRIVATE);
        ActivityManager.MemoryInfo mem=new ActivityManager.MemoryInfo();
        ((ActivityManager)context.getSystemService(Context.ACTIVITY_SERVICE)).getMemoryInfo(mem);
        resident=Math.min(384L<<20,mem.totalMem/16); // physical RAM, not swap
        HandlerThread thread=new HandlerThread("IP-document-store");
        thread.start();io=new Handler(thread.getLooper());
        derived=new File(context.getNoBackupFilesDir(),"m04-paged-derived");
        viewport=BuildConfig.IP_PAGED_STAGE_A?new ViewportCoordinator(r->{if(!io.post(r))throw new IllegalStateException("Storage worker stopped");},
            ()->paged.review(),()->main.post(this::redrawCurrent),
            error->main.post(()->{if(!opening){requestedRevision=-1;show("Viewport unavailable: "+error.getMessage());}}),NativeBridge::collectPaged,true):null;
    }
    public void attach(Listener l) {
        listener=l;
        if(active==null && !busy) open(false,false);
        else if(active!=null) {l.restore(x,y,zoom);requestViewport();}
    }
    public void detach(Listener l) {if(listener==l) listener=null;}
    public void redrawCurrent() {if(listener!=null) listener.redraw();}
    public boolean acceptsInput() {return acceptsResolution()&&(viewport==null||NativeBridge.pagedInputReady());}
    public boolean acceptsResolution(){return !busy&&active!=null;}
    // Called on the GL owner. The main looper alone assembles intents.
    public void viewportSurface(long generation,int width,int height){
        if(viewport==null)return;
        main.post(()->{if(generation<contextGeneration)return;contextGeneration=generation;surfaceWidth=width;surfaceHeight=height;requestViewport();});
    }
    public void frameStarted(){if(viewport!=null)viewport.frameStarted();}
    public void frameFinished(){if(viewport==null)return;int flags=NativeBridge.pagedFrameFlags(),status=flags&255;
        if((flags&512)!=0)viewport.released();
        if(status!=frameStatus){frameStatus=status;main.post(()->{
            // Do not poll a failed GPU allocation/transaction forever; the
            // next explicit navigation or edit may retry the exact intent.
            if(frameStatus==4)requestedRevision=-1;
            if(listener!=null)listener.changed();
        });}
    }
    private void requestViewport(){requestViewport(false);}
    private void requestViewport(boolean moving){
        if(!moving){main.removeCallbacks(cameraTask);cameraDeferred=false;}
        if(viewport==null||opening||active==null||scene<=0||contextGeneration<=0||surfaceWidth<=0||surfaceHeight<=0)return;
        long revision=durable;
        if(requestedRevision==revision&&requestedScene==scene&&requestedContext==contextGeneration&&requestedX==x&&requestedY==y&&requestedZoom==zoom&&requestedWidth==surfaceWidth&&requestedHeight==surfaceHeight)return;
        try{
            boolean defer=moving&&(cameraDeferred||viewport.orderedWork()||NativeBridge.pagedDenseNavigation());
            if((moving||!NativeBridge.deferDenseSuffix(revision,scene,contextGeneration,x,y,zoom,surfaceWidth,surfaceHeight))&&
                    !viewport.request(new ViewportCoordinator.Intent(active,revision,scene,++cameraSerial,contextGeneration,x,y,zoom,surfaceWidth,surfaceHeight),!defer)){
                if(!cameraDeferred){cameraDeferred=true;requestedRevision=-1;viewport.cancel();}
                ++deferredCameraMoves;main.removeCallbacks(cameraTask);
                if(!main.postDelayed(cameraTask,48))navigationFinished();
                return;
            }
            if(cameraDeferred){main.removeCallbacks(cameraTask);cameraDeferred=false;}
            requestedRevision=revision;requestedScene=scene;requestedContext=contextGeneration;requestedX=x;requestedY=y;requestedZoom=zoom;requestedWidth=surfaceWidth;requestedHeight=surfaceHeight;
        }catch(RuntimeException failure){requestedRevision=-1;show("Viewport request failed: "+failure.getMessage());}
    }
    private void cancelViewport(){main.removeCallbacks(cameraTask);cameraDeferred=false;if(viewport!=null){requestedRevision=-1;viewport.cancel();}}
    /** Keep navigation on the active document during edits, not during a switch. */
    public boolean acceptsNavigation() {return !opening && active!=null;}
    public String status() {
        long visible=NativeBridge.revision(),stored=durable;
        String label=message.equals("Saved") && visible!=stored?"Saving":message;
        return label+(active==null?"":" | "+active.toString().substring(0,8)+" "+stored+"/"+visible)
                +(viewport==null?"":frameStatus==1?" | Paged current":frameStatus==2?" | Held frame":frameStatus==4?" | Frame failed":" | Loading geometry")
                +(viewport!=null&&active!=null?" | Raw data checked on demand":"")
                +(openFailure==null?"":" | Last open failed: "+openFailure);
    }
    private void show(String msg) {message=msg;if(listener!=null) listener.changed();}
    /** Nonblocking user barrier. One newest target subsumes older same-session
     * barriers; do not announce completion for a merely visible or queued edit. */
    public void flush() {
        if(!acceptsResolution()) {if(!busy && active==null) open(false,false);return;}
        flushView();barrierDoc=active;barrierEdit=NativeBridge.revision();barrierView=sequence;
        show("Flushing revision "+barrierEdit);
        save();
    }
    public void open(boolean create,boolean next) {
        final String action=create?"create":next?"next":"selected";
        if(busy) {
            android.util.Log.w(OPEN_TAG,"Rejected "+action+": busy; opening="+opening);
            if(!opening) {openDiagnostic="Rejected "+action+": busy";show("Document operation busy; retry");}
            return;
        }
        final long serial=++openSerial;
        openFailure=null;
        traceOpen(serial,"accepted "+action+" active="+active);
        busy=true;opening=true;cancelViewport();
        NativeBridge.suspend(true);
        flushView();
        show("Opening");
        io.post(()->{
            String phase="catalog";
            try {
                traceOpen(serial,phase);
                if(db==null) {
                    boolean known=catalogState.getBoolean("initialized",false);
                    db=DocumentDatabase.open(path,!known && !path.exists());
                    if(!known && !catalogState.edit().putBoolean("initialized",true).commit()) {
                        db.close();db=null;throw new IllegalStateException("Cannot retain catalog initialization marker");
                    }
                }
                phase="flush previous document";traceOpen(serial,phase);
                writeLatestView(); drain();
                phase="resolve "+action;traceOpen(serial,phase);
                UUID id=create?db.createDocument():next?db.next(current):db.selected();
                if(id==null) id=db.next(null);
                if(id==null) id=db.createDocument();
                final UUID target=id;
                phase="view target="+target;traceOpen(serial,phase);
                DocumentDatabase.View view=db.view(target);
                final boolean same=target.equals(current);
                if(!same) {
                    phase="activate target="+target;traceOpen(serial,phase);
                    if(viewport!=null){if(paged==null)paged=new PagedSession(db,derived,resident);var activation=paged.activate(target,view);scene=activation.scene();durable=activation.revision();}
                    else durable=activate(db,target,resident,view);
                    current=target;
                }
                traceOpen(serial,"worker completed target="+target+" same="+same);
                main.post(()->{
                    active=target; x=view.x;y=view.y;zoom=view.zoom;sequence=view.seq;viewDurable=view.seq;
                    barrierDoc=null;busy=false;opening=false;
                    if(listener!=null) listener.restore(x,y,zoom);
                    NativeBridge.suspend(false);
                    traceOpen(serial,(same?"same document ":"activated ")+target);
                    show(next && same?"Only one document":"Saved");requestViewport();
                });
            } catch(RuntimeException|OutOfMemoryError e) {
                final String failure=phase+": "+e.getClass().getSimpleName()+": "+e.getMessage();
                android.util.Log.e(OPEN_TAG,"Open "+serial+" failed at "+phase,e);
                main.post(()->{
                    busy=false;opening=false;NativeBridge.suspend(false);
                    openFailure=failure;traceOpen(serial,"failed "+failure);show("Open failed");requestViewport();
                });
            }
        });
    }
    static long activate(DocumentDatabase db,UUID target,long resident,DocumentDatabase.View view) {
        final long[] rev={0};
        String phase="load";
        try {
            android.util.Log.i(OPEN_TAG,"Activation "+target+" load");
            db.load(target,resident/512,resident/8,new DocumentDatabase.Restore() {
                public void begin(UUID doc,long r,long ceiling,long count) {
                    rev[0]=r;StorePort.begin(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),r,ceiling,count,resident);
                }
                public void stroke(long id,long prev,long next,long cr,long gr,int n,byte[] h) {
                    StorePort.stroke(id,prev,cr,gr,n,h);
                }
                public void chunk(byte[] b) {StorePort.chunk(b);}
                public void endStroke() {StorePort.endStroke();}
            });
            phase="reserve";android.util.Log.i(OPEN_TAG,"Activation "+target+" reserve");
            long first=db.reserve(target,65536);
            phase="stage";android.util.Log.i(OPEN_TAG,"Activation "+target+" stage");
            StorePort.stage(first,first+65535,resident/3);
            phase="select";android.util.Log.i(OPEN_TAG,"Activation "+target+" select");
            db.select(target);
            phase="publish";android.util.Log.i(OPEN_TAG,"Activation "+target+" publish");
            StorePort.activate(view.x,view.y,view.zoom);
            return rev[0];
        } catch(RuntimeException e) {
            android.util.Log.e(OPEN_TAG,"Activation "+target+" failed at "+phase,e);throw e;
        } finally {StorePort.discard();}
    }
    private void drain() {
        if(current==null) return;
        if(viewport!=null){durable=paged.drain();return;}
        long[] g;
        while((g=StorePort.delta(current.getMostSignificantBits(),current.getLeastSignificantBits()))!=null) {
            if(tokenBase!=g[0]) {tokenBase=g[0];token=UUID.randomUUID();}
            persist(db,current,token,g);
            StorePort.ack();durable=g[0]+1;tokenBase=-1;token=null;
        }
    }
    static void persist(DocumentDatabase db,UUID current,UUID token,long[] g) {
        CanonicalSave.persist(db,current,token,g,CanonicalSave.RESIDENT);
    }
    public void command(int op,double[] path,double tolerance) {
        if(busy || active==null) return;
        busy=true;NativeBridge.suspend(true);cancelViewport();show("Editing");
        io.post(()->{
            long previous=NativeBridge.revision();
            final int result;
            try {result=viewport==null?NativeBridge.command(op,path,tolerance):paged.command(op,path,tolerance);}
            catch(RuntimeException|OutOfMemoryError failure){main.post(()->{busy=false;NativeBridge.suspend(false);show("Edit failed: "+failure.getMessage());requestViewport();save();});return;}
            main.post(()->{
                busy=false;NativeBridge.suspend(false);
                String[] errors={"Edited","Edit conflict","Invalid edit","ID limit","Undo budget exceeded",
                        "Not enough memory","Nothing to undo/redo","Save queue full"};
                show(result>=0 && result<errors.length?errors[result]:"Edit failed");
                if(result==0 && NativeBridge.revision()!=previous) {
                    if(listener!=null) listener.redraw();
                    save();
                } else requestViewport();
            });
        });
    }
    public synchronized void save() {
        if(active==null && !busy) {open(false,false);return;}
        signal=true;
        if(drainPosted) return;
        drainPosted=true;
        io.post(this::runSave);
    }
    private void runSave() {
        synchronized(this) {signal=false;}
        try {
            writeLatestView();drain();
            if(current!=null&&viewport!=null)paged.refill();
            if(current!=null && viewport==null && StorePort.needsIds()) {
                long first=db.reserve(current,65536);
                if(!StorePort.refill(first,first+65535)) throw new IllegalStateException("ID block not installed");
            }
            failures=0;
            UUID saved=current;long confirmed=durable;
            main.post(()->{
                if(busy || saved==null || !saved.equals(active)) return;
                requestViewport();
                if(saved.equals(barrierDoc)) {
                    if(confirmed<barrierEdit || viewDurable<barrierView) return;
                    barrierDoc=null;
                    show("Flushed revision "+barrierEdit);
                } else show("Saved");
            });
        } catch(RuntimeException|OutOfMemoryError e) {
            main.post(()->show("Save failed; retry Save: "+e.getMessage()));
            if(++failures<=3) {io.postDelayed(this::runSave,1000L<<failures);return;}
        }
        synchronized(this) {
            if(signal) io.post(this::runSave); else drainPosted=false;
        }
    }
    public void camera(double px,double py,double z) {
        if(!acceptsNavigation() || (x==px && y==py && zoom==z)) return;
        x=px;y=py;zoom=z;
        requestViewport(true);
        if(!navDirty) {navDirty=true;main.postDelayed(viewTask,750);}
    }
    private final Runnable viewTask=this::flushView;
    public synchronized void flushView() {
        main.removeCallbacks(viewTask);
        if(!navDirty || active==null) return;
        navDirty=false;
        latestView=new ViewWrite(active,++sequence,x,y,zoom);
        if(viewPosted) return;
        viewPosted=true;
        io.post(()->{
            synchronized(this) {viewPosted=false;}
            try {writeLatestView();}
            catch(RuntimeException e) {main.post(()->show("View save failed: "+e.getMessage()));}
        });
    }
    private void writeLatestView() {
        ViewWrite v;
        synchronized(this) {v=latestView;}
        if(v==null) return;
        if(!db.saveView(v.doc,v.seq,v.x,v.y,v.z) && db.view(v.doc).seq<v.seq)
            throw new IllegalStateException("Camera save not acknowledged");
        synchronized(this) {if(latestView==v) latestView=null;}
        main.post(()->{if(v.doc.equals(active)) viewDurable=Math.max(viewDurable,v.seq);});
    }
}
