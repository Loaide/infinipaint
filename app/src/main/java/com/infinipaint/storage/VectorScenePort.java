package com.infinipaint.storage;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.Objects;
import java.util.UUID;
import java.util.function.BooleanSupplier;

/** Single storage-worker producer of ordered, transactional vector resources.
 * The cache is a working set, not a complete-scene admission requirement. */
public final class VectorScenePort {
    public record Window(double left,double top,double right,double bottom) {
        public Window {
            if(!Double.isFinite(left)||!Double.isFinite(top)||!Double.isFinite(right)||!Double.isFinite(bottom)||left>right||top>bottom)
                throw new IllegalArgumentException("Invalid vector window");
        }
        boolean covers(Window w){return left<=w.left&&top<=w.top&&right>=w.right&&bottom>=w.bottom;}
    }
    public record Request(UUID doc,long scene,long revision,Window window,long serial) {}
    public record Base(UUID doc,long scene,long revision,Window window,long serial) {
        boolean covers(Request r){return doc.equals(r.doc)&&scene==r.scene&&revision==r.revision&&window.covers(r.window);}
    }
    public enum Result { READY, REUSED, BUSY, OBSOLETE }
    public record Prepared(Result result,Base base) {}
    /** Synchronous consumer on the storage worker. Stage privately, never
     * render or publish a prefix. A group view expires when group() returns.
     * Store/upload/partition using independent resource credits; never wait
     * for UI or GPU completion while inside the pinned SQLite transaction.
     * seal() only makes an immutable source-complete base eligible for frame
     * acquisition, NOT presentation. It runs after successful SQL EOF.
     * abort() must release the candidate, including after a failing begin or
     * seal, and must not invalidate the consumer's prior complete base. */
    public interface Sink {
        void begin(Base base);
        // Optional direct reuse of an exact resource already verified for
        // this activation. A true result pins it until seal/abort; neither
        // callback may retain the metadata view or wait on device work.
        // The port still emits the reference in its exact paint position.
        default boolean retainGroup(ByteBuffer metadata){return false;}
        default void reference(ByteBuffer metadata){throw new IllegalStateException("No retained vector resource");}
        void group(ByteBuffer wire);
        void seal(Base base,long groups,long packets);
        void abort(Base base);
    }
    private static final int HEADER=40,META=160,PACKET=172;
    private static final long GROUP_OVERHEAD=512,MIN_BUDGET=1L<<20,MAX_BUDGET=128L<<20;
    private static final class Key {
        final byte[] meta;final int hash;
        Key(byte[] p,int at){meta=Arrays.copyOfRange(p,at,at+META);hash=Arrays.hashCode(meta);}
        @Override public int hashCode(){return hash;}
        @Override public boolean equals(Object o){return o instanceof Key k&&Arrays.equals(meta,k.meta);}
    }
    private static final class Group {
        final byte[] wire;final long attempt;
        Group(byte[] wire,long attempt){this.wire=wire;this.attempt=attempt;}
        long charge(){return GROUP_OVERHEAD+wire.length;}
    }
    public record Stats(long builds,long coveredHits,long reusedGroups,long loadedGroups,long cachedBytes,long peakCachedBytes,long evictions,long backendReferences) {}
    private final long budget;
    // Cache only accessed by the storage worker. Publication monitor protects
    // intents and receipts, never callbacks, cache walks, source I/O or GPU.
    private final LinkedHashMap<Key,Group> cache=new LinkedHashMap<>(16,.75f,true);
    private UUID cacheDoc;private long cacheScene;
    private long charge,peak,evictions,builds,hits,reused,loaded,backendReferences;
    private Request desired;private Base current;private Sink currentSink;private boolean building;
    private long serial,invalidatedAt;
    private volatile Stats counters=new Stats(0,0,0,0,0,0,0,0);
    public VectorScenePort(long cacheBudget){
        if(cacheBudget<MIN_BUDGET||cacheBudget>MAX_BUDGET)throw new IllegalArgumentException("Vector cache budget");
        budget=cacheBudget;
    }
    public synchronized Request request(UUID doc,long scene,long revision,Window w){
        Objects.requireNonNull(doc);Objects.requireNonNull(w);if(scene<=0||revision<0)throw new IllegalArgumentException("scene/revision");
        serial=Math.incrementExact(serial);desired=new Request(doc,scene,revision,w,serial);return desired;
    }
    /** Invalidate receipts on source switch or backend resource loss. */
    public synchronized void invalidate(){invalidatedAt=serial;desired=null;current=null;currentSink=null;}
    private synchronized boolean obsolete(Request r,Window coverage){
        return r.serial<=invalidatedAt||desired==null||!desired.doc.equals(r.doc)||desired.scene!=r.scene||desired.revision!=r.revision||!coverage.covers(desired.window);
    }
    public Stats stats(){return counters;}
    private void updateStats(){counters=new Stats(builds,hits,reused,loaded,charge,peak,evictions,backendReferences);}
    private static ByteBuffer le(byte[] b){return ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);}
    private void put(Key key,byte[] data,int at,int len,long attempt){
        long bytes=GROUP_OVERHEAD+len;
        if(bytes>budget||cache.containsKey(key))return;
        while(charge>budget-bytes){var it=cache.entrySet().iterator();var old=it.next();charge-=old.getValue().charge();it.remove();evictions++;}
        Group g=new Group(Arrays.copyOfRange(data,at,at+len),attempt);cache.put(key,g);charge+=g.charge();peak=Math.max(peak,charge);
    }
    // Do not expose cache entries from an aborted candidate. The bounded
    // cache itself is the rollback inventory; no unbounded per-scene log.
    private void discardAttempt(long attempt){
        var it=cache.values().iterator();while(it.hasNext()){Group g=it.next();if(g.attempt==attempt){charge-=g.charge();it.remove();}}
    }
    /** Stream arbitrarily many ordered groups across bounded wire pages. No
     * complete scene byte[]/list is retained here. Successful sink receipts
     * may be reused for covered camera intents while the sink owns them. */
    Prepared stream(DocumentDatabase.SpanReview review,Request request,Window prefetch,BooleanSupplier cancelled,Sink sink){
        Objects.requireNonNull(review);Objects.requireNonNull(request);Objects.requireNonNull(prefetch);Objects.requireNonNull(cancelled);Objects.requireNonNull(sink);
        if(!prefetch.covers(request.window)||!review.doc.equals(request.doc)||review.vectorRevision()!=request.revision)
            throw new IllegalArgumentException("Vector source mismatch");
        Base hit=null;
        synchronized(this){
            if(obsolete(request,prefetch))return new Prepared(Result.OBSOLETE,null);
            if(building)return new Prepared(Result.BUSY,null);
            if(current!=null&&currentSink==sink&&current.covers(desired))hit=current;
            else building=true;
        }
        if(hit!=null){
            if(cancelled.getAsBoolean()||obsolete(request,hit.window))return new Prepared(Result.OBSOLETE,null);
            synchronized(this){if(current!=hit||currentSink!=sink||obsolete(request,hit.window))return new Prepared(Result.OBSOLETE,null);
                hits++;updateStats();return new Prepared(Result.REUSED,hit);}
        }
        Base base=new Base(request.doc,request.scene,request.revision,prefetch,request.serial);
        boolean sealed=false,started=false;
        try {
            if(!request.doc.equals(cacheDoc)||cacheScene!=request.scene){cache.clear();charge=0;cacheDoc=request.doc;cacheScene=request.scene;}
            started=true;sink.begin(base);
            Stage stage=new Stage(sink,base.serial);
            review.visitVectors(prefetch.left,prefetch.top,prefetch.right,prefetch.bottom,()->cancelled.getAsBoolean()||obsolete(request,prefetch),stage);
            if(cancelled.getAsBoolean()||review.vectorRevision()!=request.revision||obsolete(request,prefetch))return new Prepared(Result.OBSOLETE,null);
            // A concurrent intent can supersede this receipt during seal.
            // The renderer must validate its base against the current frame
            // identity and coverage at acquisition; seal never displays it.
            sink.seal(base,stage.groups,stage.packets);sealed=true;
            synchronized(this){
                builds++;
                if(obsolete(request,prefetch)){if(currentSink==sink){current=null;currentSink=null;}return new Prepared(Result.OBSOLETE,null);}
                current=base;currentSink=sink;return new Prepared(Result.READY,base);
            }
        } finally {
            try{if(!sealed){discardAttempt(base.serial);if(started)sink.abort(base);}}
            finally{synchronized(this){building=false;updateStats();}}
        }
    }
    private final class Stage implements SpanPort.VectorVisitor {
        final Sink sink;final long attempt;long groups,packets;boolean[] retained;
        Stage(Sink sink,long attempt){this.sink=sink;this.attempt=attempt;}
        @Override public byte[] select(byte[] plan){
            var p=le(plan);int n=p.getInt(8),missing=0,count=0;
            // Do not mutate the cache between select and accept: all hits
            // remain resident even when the wire page exceeds cache credit.
            retained=new boolean[n];byte[] selected=Arrays.copyOf(plan,plan.length);
            for(int i=0;i<n;i++){
                int at=HEADER+i*META,k=p.getInt(at+28);
                if(k<=0||k>64)throw new IllegalStateException("Vector group count");
                if(sink.retainGroup(metaView(plan,at))){retained[i]=true;continue;}
                if(!cache.containsKey(new Key(plan,at))){System.arraycopy(plan,at,selected,HEADER+missing*META,META);missing++;count+=k;}
            }
            if(missing==0)return null;
            le(selected).putInt(8,missing).putInt(12,count);return Arrays.copyOf(selected,HEADER+missing*META);
        }
        private ByteBuffer metaView(byte[] plan,int at){return ByteBuffer.wrap(plan,at,META).slice().asReadOnlyBuffer().order(ByteOrder.LITTLE_ENDIAN);}
        @Override public void accept(byte[] plan,byte[] data){
            var p=le(plan);int n=p.getInt(8),at=HEADER,readGroups=0,readPackets=0;
            if(data!=null&&(data.length<HEADER||le(data).getInt(0)!=0x44505649||le(data).getInt(4)!=1||!Arrays.equals(plan,16,40,data,16,40)))
                throw new IllegalStateException("Foreign vector data");
            if(retained==null||retained.length!=n)throw new IllegalStateException("Missing vector selection");
            for(int i=0;i<n;i++){
                int metaAt=HEADER+i*META,k=p.getInt(metaAt+28),len=META+k*PACKET;
                if(retained[i]){sink.reference(metaView(plan,metaAt));reused++;backendReferences++;
                    groups=Math.incrementExact(groups);packets=Math.addExact(packets,k);continue;}
                Key key=new Key(plan,metaAt);
                Group g=cache.get(key);
                ByteBuffer view;
                if(g==null){
                    if(data==null||at>data.length-len||!Arrays.equals(key.meta,0,META,data,at,at+META))throw new IllegalStateException("Missing vector packet");
                    view=ByteBuffer.wrap(data,at,len).slice();at+=len;loaded++;readGroups++;readPackets+=k;
                }else{view=ByteBuffer.wrap(g.wire);reused++;}
                sink.group(view.asReadOnlyBuffer().order(ByteOrder.LITTLE_ENDIAN));
                groups=Math.incrementExact(groups);packets=Math.addExact(packets,k);
            }
            if(data!=null&&(at!=data.length||readGroups!=le(data).getInt(8)||readPackets!=le(data).getInt(12)))throw new IllegalStateException("Trailing vector data");
            retained=null;
            // Admit independently after all hits on this page have been used.
            // Never pin a whole scene, nor evict a not-yet-consumed page hit.
            if(data!=null){at=HEADER;while(at<data.length){int len=META+le(data).getInt(at+28)*PACKET;put(new Key(data,at),data,at,len,attempt);at+=len;}}
        }
    }
}
