package com.infinipaint.storage;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.Arrays;
import java.util.List;
import java.util.ArrayList;
import java.util.Random;
import java.util.UUID;
import android.database.sqlite.SQLiteException;
import android.database.sqlite.SQLiteDatabase;
import static com.infinipaint.storage.SpanJniHostTest.*;
/** The production Java DocumentDatabase/Writer and native span bridge, direct host SQLite. */
final class SpanSqliteHostTest {
    static void insert(DocumentDatabase.Writer w,Row r,long prev){w.insertAfter(r.id,prev,r.header,r.raw.length/36,i->Arrays.copyOfRange(r.raw,i*CHUNK,Math.min(r.raw.length,(i+1)*CHUNK)));}
    static byte[] bytes(DocumentDatabase.SpanBatch batch){ByteBuffer p=batch.packets();check(p.isReadOnly(),"readonly batch");byte[] b=new byte[p.remaining()];p.get(b);return b;}
    static byte[] view(DocumentDatabase.SpanReview review){return bytes(review.completeViewport(1,2,3,-100,-100,1000,100,()->false));}
    static void stale(Runnable action){try{action.run();}catch(SQLiteException expected){return;}throw new AssertionError("expected stale revision");}
    // Compare canonical paint order across read-ahead boundaries and verify
    // malformed source is rejected before an existing derived image changes.
    static void walkPages(Path root)throws Exception {
        Path path=root.resolve("walk.sqlite"),derived=Files.createDirectory(root.resolve("walk-derived"));
        UUID doc;byte[] expected;
        List<Row> rows=new ArrayList<>();List<Long> ids=new ArrayList<>();
        for(long i=1;i<=257;i++)ids.add(i);java.util.Collections.shuffle(ids,new Random(671));
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            doc=db.createDocument();db.reserve(doc,257);
            for(int i=0;i<ids.size();i++){long prev=i==0?0:ids.get(i-1),next=i==256?0:ids.get(i+1);
                rows.add(new Row(new Row(ids.get(i),prev,next,i==128?4097:i==256?129:1+(i%17),i*12),prev,next,1,1));}
            db.commit(doc,0,ids.get(0),ids.get(256),257,w->{long prev=0;for(Row r:rows){insert(w,r,prev);prev=r.id;}});
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                expected=bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false));
                compareAt(expected,new Source(rows),ids,1);
                long[] c=db.spanWalkCounters();check(c[0]==6&&c[1]==514&&c[2]==510&&c[3]==12&&c[4]<=128L*(156+128*36),"cold read-ahead stats "+Arrays.toString(c));
            }
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(r.counters()[0]==0&&Arrays.equals(expected,bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false))),"warm linked walk parity");
            }
            var polls=new java.util.concurrent.atomic.AtomicInteger();try{db.prepareSpanReview(derived.toFile(),doc,()->polls.incrementAndGet()>60);throw new AssertionError("cancel ignored");}
            catch(IllegalStateException ok){check(polls.get()>60,"cancel reached");}
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){check(r.counters()[0]==0,"cancel preserves previous generation");}
        }
        byte[] good=Files.readAllBytes(derived.resolve("pages.bin"));
        long target=ids.get(127),next=ids.get(128);String key=doc.toString();
        var flags=new SQLiteDatabase.OpenParams.Builder().setOpenFlags(SQLiteDatabase.OPEN_READWRITE).build();
        String[] corrupt={"INSERT INTO chunk(doc,id,ordinal,data) SELECT doc,id,1,data FROM chunk WHERE doc=? AND id=? AND ordinal=0", "UPDATE chunk SET data=zeroblob(length(data)) WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET next=0 WHERE doc=? AND id=?", "DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=0"};
        String[] repair={"DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=1", "UPDATE chunk SET data=? WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET next=? WHERE doc=? AND id=?", "INSERT INTO chunk(data,doc,id,ordinal) VALUES(?,?,?,0)"};
        for(int i=0;i<corrupt.length;i++){
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(corrupt[i],new Object[]{key,target});}
            try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),false)){
                try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){throw new AssertionError("corruption accepted "+i+" builds="+r.counters()[0]);}
                catch(RuntimeException ok){check(Arrays.equals(good,Files.readAllBytes(derived.resolve("pages.bin"))),"canonical failure changed derived backing");}
            }
            Object[] args=i==0?new Object[]{key,target}:i==2?new Object[]{next,key,target}:new Object[]{rows.get(127).raw,key,target};
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(repair[i],args);}
            try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),false);DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(r.counters()[0]==0&&Arrays.equals(expected,bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false))),"repair exact warm parity "+i);
            }
        }
        System.out.println("PASS bounded linked read-ahead: 257 shuffled IDs, page boundaries, inline and long chunk fallback, warm parity, cancellation, extra/missing chunk, wrong digest and broken link rejected before derived mutation");
    }
    static void pointReads(Path root)throws Exception{
        Path path=root.resolve("points.sqlite"),derived=Files.createDirectory(root.resolve("point-derived"));
        var flags=new SQLiteDatabase.OpenParams.Builder().setOpenFlags(SQLiteDatabase.OPEN_READWRITE).build();
        Row a=new Row(1,0,2,1,0),b=new Row(2,1,3,128,10),c=new Row(3,2,0,129,20);
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,3);db.commit(doc,0,1,3,3,w->{insert(w,a,0);insert(w,b,1);insert(w,c,2);});
            String key=doc.toString();
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                byte[] reference=view(r);long[] stats=db.spanPointCounters();
                check(stats[0]==3&&stats[1]==2&&stats[2]==2&&stats[3]==128*36,"point SQL path "+Arrays.toString(stats));
                String[] bad={"INSERT INTO chunk(doc,id,ordinal,data) SELECT doc,id,1,data FROM chunk WHERE doc=? AND id=? AND ordinal=0", "UPDATE chunk SET data=zeroblob(length(data)) WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET prev=0 WHERE doc=? AND id=?", "DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=0"};
                String[] good={"DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=1", "UPDATE chunk SET data=? WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET prev=? WHERE doc=? AND id=?", "INSERT INTO chunk(data,doc,id,ordinal) VALUES(?,?,?,0)"};
                for(int i=0;i<bad.length;i++){
                    try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(bad[i],new Object[]{key,2L});}
                    try{view(r);throw new AssertionError("point corruption accepted "+i);}catch(RuntimeException expected){}
                    Object[] params=i==0?new Object[]{key,2L}:i==2?new Object[]{1L,key,2L}:new Object[]{b.raw,key,2L};
                    try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(good[i],params);}
                    check(Arrays.equals(reference,view(r)),"point repair parity "+i);
                }
                System.out.println("PASS bounded point read: inline 1/128 samples, strict 129 fallback, extra/missing chunk, corrupt digest and broken neighbor rejected after activation; exact recovery");
            }
        }
    }
    static byte[] selectGroups(byte[] plan,int first,int n){
        byte[] out=Arrays.copyOf(plan,40+n*160);System.arraycopy(plan,40+first*160,out,40,n*160);
        int count=0;for(int i=0;i<n;i++)count+=le(out).getInt(40+i*160+28);
        le(out).putInt(8,n).putInt(12,count);return out;
    }
    static void vectorPort(Path root)throws Exception{
        final int n=400, samples=128;
        Path path=root.resolve("vector.sqlite"),derived=Files.createDirectory(root.resolve("vector-derived"));
        List<Row> rows=new ArrayList<>();
        for(int i=0;i<n;i++){
            Row a=new Row(i+1,i,i+1==n?0:i+2,samples,0);
            var raw=le(a.raw);for(int j=0;j<samples;j++){
                double t=j*.11;raw.putDouble(j*36,20+(i%20)*30+8*Math.sin(t)+.05*j);
                raw.putDouble(j*36+8,20+(i/20)*30+8*Math.sin(2*t));raw.putDouble(j*36+16,1+j*.005);
                raw.putFloat(j*36+24,.5f+.4f*(float)Math.sin(t));
            }
            System.arraycopy(digest(a.header,a.raw),0,a.metadata,124,32);rows.add(new Row(a,a.prev,a.next,1,1));
        }
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,n);db.commit(doc,0,1,n,n,w->{long prev=0;for(Row a:rows){insert(w,a,prev);prev=a.id;}});
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                long[] before=r.counters();byte[] plan=r.vectorPlan(-100,-100,1000,1000,4096,()->false);long[] after=r.counters();
                int groups=le(plan).getInt(8),packets=le(plan).getInt(12);
                check(le(plan).getInt(0)==0x4c505649&&le(plan).getLong(16)==1&&groups>n&&packets>38836&&plan.length==40+160*groups,"vector plan dimensions");
                check(before[4]==after[4]&&before[5]==after[5]&&before[3]==after[3],"metadata-only plan");
                rejects(()->r.vectorPlan(-100,-100,1000,1000,1,()->false));
                rejects(()->r.vectorRead(plan,()->false)); // exceeds per-transfer credit, never truncate
                byte[] selected=selectGroups(plan,0,1),data=r.vectorRead(selected,()->false);
                check(le(data).getInt(0)==0x44505649&&Arrays.equals(selected,40,200,data,40,200),"vector selected exact header");
                int count=le(selected).getInt(12),first=le(selected).getInt(64);byte[] expected=oracle(rows.get(0),first,count);
                for(int i=0;i<count;i++)check(Arrays.equals(data,200+i*172,332+i*172,expected,108+i*164,240+i*164),"vector coefficients oracle");
                byte[] wrong=selected.clone();wrong[24]^=1;rejects(()->r.vectorRead(wrong,()->false));
                byte[] stalePlan=selected.clone();stalePlan[16]^=1;rejects(()->r.vectorRead(stalePlan,()->false));
                byte[] bad=selected.clone();bad[168]^=1;rejects(()->r.vectorRead(bad,()->false));
                var polls=new java.util.concurrent.atomic.AtomicInteger();rejects(()->r.vectorRead(selected,()->polls.incrementAndGet()>5));
                long chords=0;int seen=0;for(int i=0;i<groups;i+=64){byte[] subset=selectGroups(plan,i,Math.min(64,groups-i));byte[] batch=r.vectorRead(subset,()->false);int p=40;
                    check(le(batch).getInt(0)==0x44505649,"data magic");
                    for(int g=0;g<le(subset).getInt(8);g++){int k=le(batch).getInt(p+28);check(Arrays.equals(subset,40+g*160,200+g*160,batch,p,p+160),"packet group identity");p+=160;for(int j=0;j<k;j++){chords+=le(batch).getInt(p+168)/6;seen++;p+=172;}}
                    check(p==batch.length,"data extent");
                }
                check(seen==packets&&chords*216>8L*1024*1024,"aggregate beyond GLES budget");
                check(Arrays.equals(plan,r.vectorPlan(-100,-100,1000,1000,4096,()->false)),"plan deterministic");
                System.out.printf("PASS vector source port: %d looped pressure strokes, %d samples, %d groups, %d packets, %d chords (%d expanded bytes), bounded selected transfers, no raw reads in plan, exact oracle, foreign UUID/stale revision/digest/cancel/credit rejection%n",n,n*samples,groups,packets,chords,chords*216);
            }
            long[] openBefore=db.spanWalkCounters();
            try(DocumentDatabase.SpanReview r=db.prepareSpanReopen(derived.toFile(),doc,()->false)){
                long[] openAfter=db.spanWalkCounters();
                check(r.counters()[0]==0&&r.counters()[4]==0&&r.counters()[5]==0&&openAfter[2]==openBefore[2]&&openAfter[3]==openBefore[3],"metadata-only verified catalog reopen");
                byte[] plan=r.vectorPlan(-100,-100,1000,1000,4096,()->false);r.vectorRead(selectGroups(plan,le(plan).getInt(8)-1,1),()->false);
                // Stream every packet across 4 MiB boundaries, compare metadata to original plan.
                int[] groups={0},packets={0},pages={0};
                r.visitVectors(-100,-100,1000,1000,()->false,new SpanPort.VectorVisitor(){
                    public byte[] select(byte[] p){return p;}
                    public void accept(byte[] p,byte[] data){pages[0]++;int at=40;for(int i=0;i<le(p).getInt(8);i++){
                        int k=le(p).getInt(40+160*i+28);
                        check(Arrays.equals(plan,40+160*groups[0],200+160*groups[0],data,at,at+160),"stream paint order");
                        groups[0]++;packets[0]+=k;at+=160+k*172;
                    }check(at==data.length&&data.length<=4*1024*1024,"bounded page extent");}
                });
                check(groups[0]==le(plan).getInt(8)&&packets[0]==le(plan).getInt(12)&&pages[0]>1,"stream complete exact group sequence");
                scenePort(r,doc);
                System.out.printf("PASS metadata-only reopen and paginated vector stream: %d pages %d groups %d packets, zero raw replay on open%n",pages[0],groups[0],packets[0]);
            }
            // Deferred raw corruption must reject before selected data exposure.
            var flags=new SQLiteDatabase.OpenParams.Builder().setOpenFlags(SQLiteDatabase.OPEN_READWRITE).build();
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL("UPDATE chunk SET data=zeroblob(length(data)) WHERE doc=? AND id=?",new Object[]{doc.toString(),1L});}
            try(DocumentDatabase.SpanReview r=db.prepareSpanReopen(derived.toFile(),doc,()->false)){
                check(r.counters()[4]==0,"offscreen bytes not verified at reopen");
                byte[] plan=r.vectorPlan(-100,-100,1000,1000,4096,()->false);rejects(()->r.vectorRead(selectGroups(plan,0,1),()->false));
            }
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL("UPDATE chunk SET data=? WHERE doc=? AND id=?",new Object[]{rows.get(0).raw,doc.toString(),1L});}
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(r.counters()[0]==0,"strict recovery after repair");
            }
            System.out.println("PASS deferred source corruption refused on selected read; strict verification preserved");
        }
    }
    // Bounded test consumer: no retained group data, private rolling receipt
    // until seal. Compare exact metadata/packet order with the source.
    static class CountingSink implements VectorScenePort.Sink {
        long groups,packets,bytes,seals,aborts,checksum,committedChecksum,committedGroups;boolean staged;
        byte[] oracle;
        public void begin(VectorScenePort.Base b){check(!staged,"candidate already active");staged=true;groups=packets=bytes=checksum=0;}
        public void group(ByteBuffer wire){
            check(staged&&wire.isReadOnly()&&wire.order()==ByteOrder.LITTLE_ENDIAN,"read-only callback wire");
            int k=wire.getInt(28);check(wire.remaining()==160+k*172,"group extent");
            if(oracle!=null){byte[] meta=new byte[160];wire.duplicate().get(meta);check(Arrays.equals(oracle,40+160*(int)groups,200+160*(int)groups,meta,0,160),"exact stream paint order");}
            groups++;packets+=k;bytes+=wire.remaining();while(wire.hasRemaining())checksum=checksum*31+(wire.get()&255);
        }
        public void seal(VectorScenePort.Base b,long g,long p){check(staged&&g==groups&&p==packets,"complete source receipt");staged=false;seals++;committedChecksum=checksum;committedGroups=groups;}
        public void abort(VectorScenePort.Base b){staged=false;aborts++;}
    }
    static void scenePort(DocumentDatabase.SpanReview r,UUID doc){
        long rev=r.vectorRevision(),scene=1;
        var port=new VectorScenePort(16L<<20);var sink=new CountingSink();
        var left=new VectorScenePort.Window(-100,-100,300,1000);var leftPrefetch=new VectorScenePort.Window(-100,-100,400,1000);
        var right=new VectorScenePort.Window(250,-100,800,1000);var rightPrefetch=new VectorScenePort.Window(200,-100,850,1000);
        var a=port.request(doc,scene,rev,left);check(port.stream(r,a,leftPrefetch,()->false,sink).result()==VectorScenePort.Result.READY&&sink.groups>0,"left scene ready");
        long oldGroups=sink.groups;long[] before=r.counters();var covered=port.request(doc,scene,rev,new VectorScenePort.Window(0,0,250,500));
        check(port.stream(r,covered,leftPrefetch,()->false,sink).result()==VectorScenePort.Result.REUSED&&Arrays.equals(before,r.counters())&&sink.seals==1,"covered camera: zero retrieval");
        var b=port.request(doc,scene,rev,right);sink.oracle=r.vectorPlan(200,-100,850,1000,4096,()->false);
        check(port.stream(r,b,rightPrefetch,()->false,sink).result()==VectorScenePort.Result.READY&&sink.groups==le(sink.oracle).getInt(8),"shifted scene exact order");
        var stats=port.stats();check(stats.reusedGroups()>0&&stats.loadedGroups()>oldGroups,"incremental resident reuse");
        sink.oracle=null;long good=sink.committedChecksum,goodSeals=sink.seals;
        var fail=port.request(doc,scene,rev,left);var polls=new java.util.concurrent.atomic.AtomicInteger();rejects(()->port.stream(r,fail,leftPrefetch,()->polls.incrementAndGet()>10,sink));
        check(sink.aborts==1&&sink.seals==goodSeals&&sink.committedChecksum==good,"cancelled candidate not sealed");
        var move=port.request(doc,scene,rev,left);var latest=new java.util.concurrent.atomic.AtomicReference<VectorScenePort.Request>();
        check(port.stream(r,move,leftPrefetch,()->{if(latest.get()==null)latest.set(port.request(doc,scene,rev,new VectorScenePort.Window(0,0,250,500)));return false;},sink).result()==VectorScenePort.Result.READY,"compatible camera supersession");
        check(port.stream(r,latest.get(),leftPrefetch,()->false,sink).result()==VectorScenePort.Result.REUSED,"newest covered intent uses receipt");
        var inv=port.request(doc,scene,rev,right);var triggered=new java.util.concurrent.atomic.AtomicBoolean();
        rejects(()->port.stream(r,inv,rightPrefetch,()->{if(triggered.compareAndSet(false,true)){port.invalidate();port.request(doc,scene,rev,right);}return false;},sink));
        check(sink.aborts==2,"resource loss invalidates pending stream");
        var small=new VectorScenePort(1L<<20);var full=new VectorScenePort.Window(-100,-100,1000,1000);var all=new CountingSink();
        // Retain exactly one previously verified group outside the CPU cache.
        var retained=new CountingSink(){byte[] first;boolean canReuse;int refs;
            @Override public void group(ByteBuffer b){if(first==null){first=new byte[b.remaining()];b.duplicate().get(first);}super.group(b);}
            @Override public boolean retainGroup(ByteBuffer m){if(!canReuse||first==null)return false;byte[] a=new byte[m.remaining()];m.get(a);return Arrays.equals(first,0,160,a,0,160);}
            @Override public void reference(ByteBuffer m){refs++;group(ByteBuffer.wrap(first).asReadOnlyBuffer().order(ByteOrder.LITTLE_ENDIAN));}
            @Override public void seal(VectorScenePort.Base b,long g,long p){super.seal(b,g,p);canReuse=true;}
        };
        var req=small.request(doc,scene,rev,full);check(small.stream(r,req,full,()->false,retained).result()==VectorScenePort.Result.READY,"oversize complete stream");all=retained;
        check(all.bytes>(1L<<20)&&all.groups>0&&small.stats().peakCachedBytes()<=(1L<<20)&&small.stats().evictions()>0,"working set, not complete-scene budget");
        long expected=all.committedChecksum;small.invalidate();req=small.request(doc,scene,rev,full);
        check(small.stream(r,req,full,()->false,all).result()==VectorScenePort.Result.READY&&all.committedChecksum==expected&&retained.refs==1&&small.stats().backendReferences()==1,"eviction replay and backend reference exact");
        check(small.stream(r,req,full,()->true,all).result()==VectorScenePort.Result.OBSOLETE,"cancelled covered hit refused");
        var fault=new VectorScenePort(4L<<20);var broken=new CountingSink(){@Override public void group(ByteBuffer wire){if(groups>=450)throw new IllegalStateException("late consumer failure");super.group(wire);}};
        var faulty=fault.request(doc,scene,rev,full);rejects(()->fault.stream(r,faulty,full,()->false,broken));
        check(broken.aborts==1&&broken.seals==0&&fault.stats().peakCachedBytes()>0&&fault.stats().cachedBytes()==0,"late aborted candidate cache rolled back");
        System.out.printf("PASS bounded transactional scene: reused=%d loaded=%d; streamed %d bytes with %d-byte peak cache, evictions=%d; exact order/eviction, retained backend reference, late abort rollback, cancellation and resource-loss invalidation%n",port.stats().reusedGroups(),port.stats().loadedGroups(),all.bytes,small.stats().peakCachedBytes(),small.stats().evictions());
    }
    static void largeVectorCorpus(Path root)throws Exception{
        final int n=4300,samples=128;
        Path path=root.resolve("large-vector.sqlite"),derived=Files.createDirectory(root.resolve("large-vector-derived"));
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,n);db.commit(doc,0,1,n,n,w->{
                for(int i=0;i<n;i++){
                    Row a=new Row(i+1,i,i+1==n?0:i+2,samples,0);var raw=le(a.raw);
                    for(int j=0;j<samples;j++){double t=j*.11;raw.putDouble(j*36,20+(i%100)*50+8*Math.sin(t)+.05*j);raw.putDouble(j*36+8,20+(i/100)*40+8*Math.sin(2*t));raw.putDouble(j*36+16,1+j*.005);raw.putFloat(j*36+24,.5f+.4f*(float)Math.sin(t));}
                    insert(w,a,i);
                }
            });
            long t=System.nanoTime();try(var r=db.prepareSpanReview(derived.toFile(),doc,()->false)){check(r.counters()[0]==1,"large handwriting catalog build");}
            long cold=(System.nanoTime()-t)/1000000;t=System.nanoTime();
            try(var r=db.prepareSpanReopen(derived.toFile(),doc,()->false)){
                long reopen=(System.nanoTime()-t)/1000000;check(r.counters()[4]==0&&r.counters()[5]==0,"large reopen no raw replay");
                int[] groups={0},packets={0};long[] last={0};int[] end={0};long[] before=r.counters();
                r.visitVectors(-100,-100,10000,10000,()->false,new SpanPort.VectorVisitor(){
                    public byte[] select(byte[] p){return null;}
                    public void accept(byte[] p,byte[] data){check(data==null,"metadata only");var b=le(p);for(int i=0;i<b.getInt(8);i++){
                        int at=40+i*160;long id=b.getLong(at);int first=b.getInt(at+24),count=b.getInt(at+28);
                        if(id!=last[0]){check(id==last[0]+1&&first==0,"ordered stroke continuation");last[0]=id;end[0]=0;}
                        check(first==end[0],"span continuation");end[0]+=count;groups[0]++;packets[0]+=count;
                    }}
                });
                check(last[0]==n&&groups[0]>8192&&packets[0]==n*samples&&before[4]==r.counters()[4]&&before[5]==r.counters()[5],"large exact multi-block plan");
                byte[] selected=r.vectorPlan(10,10,75,75,512,()->false);check(le(selected).getInt(8)>0,"sparse large document query");r.vectorRead(selectGroups(selected,0,1),()->false);
                var port=new VectorScenePort(4L<<20);var window=new VectorScenePort.Window(-100,-100,10000,10000);
                var sink=new CountingSink(){long previous;int nextSpan;
                    @Override public void begin(VectorScenePort.Base b){super.begin(b);previous=0;nextSpan=0;}
                    @Override public void group(ByteBuffer wire){long id=wire.getLong(0);int first=wire.getInt(24),count=wire.getInt(28);
                        if(id!=previous){check(id==previous+1&&first==0,"streamed stroke order");previous=id;nextSpan=0;}
                        check(first==nextSpan,"streamed span order");nextSpan+=count;super.group(wire);
                    }
                };
                long begin=System.nanoTime();check(port.stream(r,port.request(doc,1,r.vectorRevision(),window),window,()->false,sink).result()==VectorScenePort.Result.READY,"large streamed scene sealed");
                check(sink.groups==groups[0]&&sink.packets==packets[0]&&sink.bytes>(32L<<20)&&port.stats().peakCachedBytes()<=(4L<<20)&&port.stats().evictions()>0,"complete large handwriting stream exceeds former scene ceiling");
                System.out.printf("PASS large handwriting actual vector payload=%d B groups=%d packets=%d cachePeak=%d B evictions=%d elapsed=%d ms (host)%n",sink.bytes,sink.groups,sink.packets,port.stats().peakCachedBytes(),port.stats().evictions(),(System.nanoTime()-begin)/1000000);
                System.out.printf("PASS %d realistic synthetic strokes, %d raw samples, %d ordered groups across 8192-row boundary, strict build=%d ms metadata reopen=%d ms (host)%n",n,n*samples,groups[0],cold,reopen);
            }
        }
    }
    public static void main(String[] args)throws Exception {
        Path root=Files.createTempDirectory("ip-sqlite-java-");Path derived=Files.createDirectory(root.resolve("derived"));
        try {
            if(args.length>0&&args[0].equals("large-vector")){largeVectorCorpus(root);return;}
            walkPages(root);pointReads(root);vectorPort(root);
            UUID doc;byte[] last;long finalRevision;
            Row a=new Row(7,0,2,17,0),b=new Row(2,7,9,33,20),c=new Row(9,2,0,5,200);
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),true)){
                doc=db.createDocument();db.reserve(doc,9);db.commit(doc,0,7,9,3,w->{insert(w,a,0);insert(w,b,7);insert(w,c,2);});db.select(doc);
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    byte[] old=view(review);check(le(old).getLong(16)==1&&review.counters()[0]==1,"initial generation");
                    // Rollback after old geometry was captured and canonical row removed.
                    try{db.commit(doc,1,7,9,2,w->{w.remove(2);throw new IllegalArgumentException("rollback test");});throw new AssertionError("rollback not raised");}
                    catch(IllegalArgumentException expected){check(expected.getMessage().equals("rollback test"),"rollback exception");}
                    check(Arrays.equals(old,view(review)),"rollback preserves old derived generation");
                    // ID reservation advances independently of canonical revision.
                    check(db.reserve(doc,10)==10,"reserve after activation");Row d=new Row(12,9,0,8,300);
                    UUID token=UUID.randomUUID();db.commit(doc,token,1,7,12,4,w->insert(w,d,9));
                    check(le(view(review)).getLong(16)==2&&review.counters()[0]==1,"append locally advances generation");
                    db.commit(doc,token,1,7,12,4,w->{throw new AssertionError("idempotent retry wrote again");});
                    check(le(view(review)).getLong(16)==2,"idempotent commit");
                    // Remove then reinsert a record with new geometry; remove a
                    // neighbor in the same transaction before capturing geometry.
                    Row changed=new Row(9,7,12,19,70);
                    db.commit(doc,2,7,12,3,w->{w.remove(2);w.remove(9);insert(w,changed,7);});
                    Source expected=new Source(List.of(new Row(a,0,9,1,1),new Row(changed,7,12,3,3),new Row(d,9,0,2,2)));
                    last=view(review);compareAt(last,expected,List.of(7L,9L,12L),3);check(review.counters()[0]==1,"middle splice no rebuild");
                    // Undo-like same geometry identity with newer content revision.
                    db.commit(doc,3,7,12,3,w->{w.remove(9);insert(w,changed,7);w.restoreGeometryRevision(9,3);});
                    last=view(review);check(le(last).getLong(16)==4&&review.counters()[0]==1,"restored geometry revision");
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(review.counters()[0]==0&&Arrays.equals(last,view(review)),"local durable generation agrees with full canonical proof");
                    db.commit(doc,4,0,0,0,DocumentDatabase.Writer::clear);stale(()->view(review));
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(le(view(review)).getLong(16)==5&&le(view(review)).getInt(8)==0,"clear canonical recovery");
                    long revision=5;var rows=new ArrayList<Row>();var rng=new Random(0x4d04);
                    for(int i=0;i<64;i++){
                        int action=rows.isEmpty()?0:rows.size()>=8?1+rng.nextInt(2):rng.nextInt(3);
                        int at=action==0?rng.nextInt(rows.size()+1):rng.nextInt(rows.size());
                        Row removed=action==0?null:rows.remove(at);long prev=at==0?0:rows.get(at-1).id;
                        Row added=action==1?null:new Row(action==0?db.reserve(doc,1):removed.id,0,0,1+rng.nextInt(39),rng.nextInt(400));
                        if(added!=null)rows.add(at,new Row(added,0,0,revision+1,revision+1));
                        long head=rows.isEmpty()?0:rows.get(0).id,tail=rows.isEmpty()?0:rows.get(rows.size()-1).id;
                        db.commit(doc,revision,head,tail,rows.size(),w->{if(removed!=null)w.remove(removed.id);if(added!=null)insert(w,added,prev);});revision++;
                        for(int j=0;j<rows.size();j++){Row r=rows.get(j);rows.set(j,new Row(r,j==0?0:rows.get(j-1).id,j+1==rows.size()?0:rows.get(j+1).id,le(r.metadata).getLong(24),le(r.metadata).getLong(32)));}
                        compareAt(view(review),new Source(rows),rows.stream().map(r->r.id).toList(),revision);
                        check(review.counters()[0]==1,"randomized edit without catalog rebuild");
                    }
                    // >256 groups: canonical commit succeeds, old native generation is retired.
                    long bigId=db.reserve(doc,1),prev=rows.isEmpty()?0:rows.get(rows.size()-1).id;
                    Row big=new Row(bigId,prev,0,17000,20000);
                    db.commit(doc,revision,rows.isEmpty()?bigId:rows.get(0).id,bigId,rows.size()+1,w->insert(w,big,prev));
                    stale(()->view(review));finalRevision=revision+1;
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(review.counters()[0]==1&&le(view(review)).getLong(16)==finalRevision,"overflow canonical recovery");
                    var bigView=review.completeViewport(1,2,3,20000,-100,20100,100,()->false);
                    check(bigView.packets().getInt(12)>0,"committed long stroke survived derived failure");
                }
            }
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),false);
                DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(db.selected().equals(doc)&&review.counters()[0]==0&&le(view(review)).getLong(16)==finalRevision,"real SQLite reopen");
            }
            System.out.println("PASS actual DocumentDatabase + host SQLite: rollback, reservation, append, idempotent retry, multi-row remove/replace, geometry identity restore, durable reopen, Clear stale/rebuild, 64 randomized exact edit comparisons, >256-group edit overflow + canonical recovery, selected document preserved");
        } finally {cleanup(root);}
    }
}
