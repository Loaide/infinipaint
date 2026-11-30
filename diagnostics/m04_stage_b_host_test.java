package com.infinipaint.storage;

import com.infinipaint.demo.NativeBridge;
import java.nio.*;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.atomic.*;
import static com.infinipaint.storage.StageAHostTest.*;

/** Real Writer -> canonical source -> paged session -> actual native GL. The
 * fixture uses identical one-sample strokes, not representative handwriting. */
final class StageBHostTest {
    static native boolean glOpenSized(int w,int h);
    static native long[] orderedBudgetProbe();
    static native boolean orderedBegin(long revision,double x,double y,double zoom);
    static native boolean orderedPage(byte[] wire);
    static native boolean orderedPresent();
    static native boolean orderedWhole(byte[] wire);
    static native void orderedDiscard();
    static native long[] orderedMetrics();
    static native void orderedExchangeReset();
    static native int orderedExchangeAdvance(int credit);
    static native long[] orderedExchangeMetrics();
    interface Place {double x(int i);double y(int i);}
    static byte[] header(){return ByteBuffer.allocate(80).order(ByteOrder.LITTLE_ENDIAN)
        .putInt(1).putInt(1).putInt(1).putInt(1).putInt(2).putFloat(1.9f)
        .putDouble(1).putDouble(.007).putDouble(1).putFloat(.2f).putFloat(.3f).putFloat(.8f).putFloat(.5f)
        .putDouble(0).putDouble(0).array();}
    static byte[] dot(double x,double y){return ByteBuffer.allocate(36).order(ByteOrder.LITTLE_ENDIAN)
        .putDouble(x).putDouble(y).putDouble(1).putFloat(.8f).putFloat(0).putFloat(0).array();}
    static UUID seed(DocumentDatabase db,int n,Place p){
        UUID doc=db.createDocument();check(db.reserve(doc,n)==1,"seed IDs");byte[] h=header();
        db.commit(doc,0,1,n,n,w->{for(int i=1;i<=n;i++){
            byte[] data=dot(p.x(i),p.y(i));w.insert(i,i-1,0,h,1,k->{check(k==0,"single chunk");return data;});
        }});return doc;
    }
    static long ms(long from){return (System.nanoTime()-from)/1000000;}
    static void cleanup(Path p)throws Exception{try(var paths=Files.walk(p)){for(Path f:paths.sorted(Comparator.reverseOrder()).toList())Files.deleteIfExists(f);}}
    static long[] metrics(){return NativeBridge.pagedMetrics();}
    static final int COMPACT_LIMIT=40960;
    // v1_span_vertices.hpp: four 32-byte corners and six uint16 indices
    // per chord, with one reusable index pattern of up to 4096 chords.
    static long compactBytes(int n){return n*128L+Math.min(n,4096)*12L;}
    static void verifyCharges(long expected){long[] m=metrics(),mem=NativeBridge.memory();
        check(m[0]==108L*(1<<20)&&m[1]==expected&&mem[5]==expected,"base charge: "+Arrays.toString(m)+" "+Arrays.toString(mem));
        check(m[2]<=1<<20&&mem[6]>=mem[5]&&m[1]<=16L<<20,"upload and GPU charge bounds");
        check(m[9]>=0&&m[10]>=m[9]&&m[10]<=16L<<20,"shared viewport allocation bounds");
    }
    static final class Fixture implements AutoCloseable {
        final Path path,derived;final DocumentDatabase db;final PagedSession owner;
        final ArrayDeque<Runnable> q=new ArrayDeque<>();final AtomicReference<Throwable> error=new AtomicReference<>();
        final AtomicInteger reads=new AtomicInteger();final ViewportCoordinator vc;
        UUID doc;long scene;
        Fixture()throws Exception{path=Files.createTempDirectory("ip-stage-b-");derived=path.resolve("derived");
            db=DocumentDatabase.open(path.resolve("canonical.sqlite").toFile(),true);owner=new PagedSession(db,derived.toFile(),384L<<20);
            vc=new ViewportCoordinator(q::add,()->{reads.incrementAndGet();return owner.review();},()->{},error::set,NativeBridge::collectPaged,true);
            context();NativeBridge.suspend(true);
        }
        void activate(UUID id){doc=id;scene=owner.activate(id,db.view(id)).scene();}
        void ask(double x,double y){NativeBridge.setCamera(x,y,1);vc.request(new ViewportCoordinator.Intent(doc,NativeBridge.revision(),scene,++camera,NativeBridge.pagedContextGeneration(),x,y,1,128,64));}
        void askExpanded(double x,double y){
            NativeBridge.setCamera(x,y,1);
            var intent=new ViewportCoordinator.Intent(doc,NativeBridge.revision(),scene,++camera,NativeBridge.pagedContextGeneration(),x,y,1,128,64);
            long ticket=SpanPort.exchangeRequest(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),intent.revision(),scene,camera,
                    intent.context(),x,y,1,128,64);
            check(ticket!=0&&owner.review().stageViewport(intent,ticket,()->false,false)==SpanPort.READY,"explicit expanded v2 boundary");
        }
        byte[] frame(int status){return pump(vc,q,status);}
        public void close(){try{vc.cancel();while(!q.isEmpty())q.removeFirst().run();NativeBridge.suspend(true);owner.close();db.close();glClose();cleanup(path);}catch(Exception e){throw new IllegalStateException(e);}}
    }
    static Place grid(){return new Place(){public double x(int i){return ((i-1)%256)*256.+32;}public double y(int i){return ((i-1)/256)*256.+32;}};}
    static Place cluster(double x,double y){return new Place(){public double x(int i){return x;}public double y(int i){return y;}};}
    static void scale(int n)throws Exception{
        try(Fixture f=new Fixture()){
            long t=System.nanoTime();UUID doc=seed(f.db,n,grid());long seedMs=ms(t);
            // Independent resident oracle for exactly the same world coordinates,
            // not translation invariance (v1 uses float shader coordinates).
            LinkedHashSet<Integer> keys=new LinkedHashSet<>();keys.add(1);Random rng=new Random(0xb04);
            while(keys.size()<33)keys.add(1+rng.nextInt(n));var ids=new ArrayList<>(keys);
            UUID reference=seed(f.db,ids.size(),new Place(){public double x(int i){return grid().x(ids.get(i-1));}public double y(int i){return grid().y(ids.get(i-1));}});
            EditorStore.activate(f.db,reference,384L<<20,f.db.view(reference));
            Map<Integer,byte[]> oracle=new HashMap<>();
            for(int k:ids){NativeBridge.setCamera(grid().x(k)-32,grid().y(k)-32,1);oracle.put(k,render());}
            NativeBridge.setCamera(0,0,1);long[] beforeWalk=f.db.spanWalkCounters();t=System.nanoTime();f.activate(doc);long openMs=ms(t);
            long[] cold=f.db.spanWalkCounters();check(cold[0]-beforeWalk[0]==3*((n+127L)/128)&&cold[1]-beforeWalk[1]==3L*n&&cold[2]==beforeWalk[2]&&cold[3]-beforeWalk[3]==4L*n,"cold bounded walk");
            f.ask(0,0);byte[] first=f.frame(1);verifyCharges(compactBytes(1));check(f.error.get()==null,"first viewport");
            equal(oracle.get(1),first,"first resident reference");
            int initial=f.reads.get();long before=metrics()[6]; // held attempts
            for(int i=0;i<64;i++){f.ask((i%15)+1,0);f.frame(1);}
            check(f.reads.get()==initial&&metrics()[6]==before,"inside coverage must not query/hold");
            // Same translated canonical mark at identical screen position.
            long max=0,sum=0;
            for(int i=1;i<ids.size();i++){int k=ids.get(i);double x=grid().x(k)-32,y=grid().y(k)-32;t=System.nanoTime();f.ask(x,y);
                equal(oracle.get(k),f.frame(1),"same-camera resident reference at "+k);long elapsed=ms(t);max=Math.max(max,elapsed);sum+=elapsed;verifyCharges(compactBytes(1));}
            long[] c=f.owner.review().counters();check(c[0]==1&&c[6]<=64L<<20&&c[7]<=32L<<20,"scale limits");
            f.ask(0,0);equal(first,f.frame(1),"return first");
            // Local canonical append in a populated document, no rebuild.
            NativeBridge.suspend(false);stroke(9876,20);check(f.owner.drain()==2,"scale edit durable");f.ask(0,0);byte[] edited=f.frame(1);
            check(f.owner.review().counters()[0]==1,"scale edit no full catalog rebuild");NativeBridge.suspend(true);
            long[] beforeWarm=f.db.spanWalkCounters();t=System.nanoTime();f.activate(doc);long warmMs=ms(t);long[] warm=f.db.spanWalkCounters();
            check(f.owner.review().counters()[0]==0&&warm[0]-beforeWarm[0]==(n+128L)/128&&warm[1]-beforeWarm[1]==n+1L&&warm[2]==beforeWarm[2]&&warm[3]==beforeWarm[3],"warm bounded walk");
            f.ask(0,0);equal(edited,f.frame(1),"warm reopened pixels");
            System.out.printf("PASS activation walk n=%d cold_ms=%d warm_ms=%d cold_SQL_pages=%d warm_SQL_pages=%d cached_payload_peak=%d%n",n,openMs,warmMs,cold[0]-beforeWalk[0],warm[0]-beforeWarm[0],warm[4]);
            System.out.printf(Locale.ROOT,"PASS connected sparse n=%d seed_ms=%d open_ms=%d navigation_32_avg_ms=%.2f max_ms=%d coverage_reuse=64 index_peak=%d dynamic_peak=%d gpu_peak=%d%n",n,seedMs,openMs,sum/32.,max,c[6],c[7],NativeBridge.memory()[6]);
        }
    }
    // B4 mixed bounded corpus: 990 short paths and 10 long 4097-sample
    // paths, deterministic pressure/time, no claim of real handwriting.
    static int sampleCount(int k){return (k-1)%100==0?4097:8+(k*37)%121;}
    static UUID seedMixed(DocumentDatabase db,List<Integer> keys){
        UUID doc=db.createDocument();check(db.reserve(doc,keys.size())==1,"mixed ids");
        db.commit(doc,0,1,keys.size(),keys.size(),w->{for(int j=0;j<keys.size();j++){
            int k=keys.get(j),n=sampleCount(k);double x=grid().x(k),y=grid().y(k);
            ByteBuffer h=ByteBuffer.wrap(header()).order(ByteOrder.LITTLE_ENDIAN);h.putFloat(48,.15f+(k%7)*.1f);
            ByteBuffer data=ByteBuffer.allocate(n*36).order(ByteOrder.LITTLE_ENDIAN);
            for(int i=0;i<n;i++){double u=(double)i/(n-1);data.putDouble(x+65*u).putDouble(y+9*Math.sin(u*6.283185307179586*(1+k%3)))
                    .putDouble(1+i*.008).putFloat(.3f+.5f*(float)(.5+.5*Math.sin(u*10))).putFloat(0).putFloat(0);}
            byte[] raw=data.array();w.insert(j+1,j,0,h.array(),n,o->Arrays.copyOfRange(raw,o*DocumentDatabase.CHUNK_BYTES,Math.min(raw.length,(o+1)*DocumentDatabase.CHUNK_BYTES)));
        }});return doc;
    }
    static void mixed(int size)throws Exception{
        try(Fixture f=new Fixture()){
            List<Integer> keys=new ArrayList<>(),reference=new ArrayList<>();for(int k=1;k<=size;k++)keys.add(k);
            reference.addAll(Arrays.asList(1,101,201,301,2,27,88,173,249,367,440,578,621,703,854,999));
            long t=System.nanoTime();UUID doc=seedMixed(f.db,keys);long seedMs=ms(t);UUID ref=seedMixed(f.db,reference);
            EditorStore.activate(f.db,ref,384L<<20,f.db.view(ref));Map<Integer,byte[]> pixels=new HashMap<>();
            for(int k:reference){NativeBridge.setCamera(grid().x(k)-16,grid().y(k)-32,1);pixels.put(k,render());}
            t=System.nanoTime();f.activate(doc);long openMs=ms(t);long nav=0,max=0;
            for(int k:reference){t=System.nanoTime();f.ask(grid().x(k)-16,grid().y(k)-32);equal(pixels.get(k),f.frame(1),"mixed same-camera canonical "+k);
                long elapsed=ms(t);nav+=elapsed;max=Math.max(max,elapsed);check(f.error.get()==null,"mixed viewport error");}
            long[] c=f.owner.review().counters();check(c[6]<=64L<<20&&c[7]<=32L<<20,"mixed index limits");
            System.out.printf(Locale.ROOT,"PASS mixed n=%d exact comparisons=%d seed_ms=%d open_ms=%d mean_query_render_ms=%.2f max_ms=%d index_peak=%d dynamic_peak=%d%n",size,reference.size(),seedMs,openMs,nav/(double)reference.size(),max,c[6],c[7]);
        }
    }
    static void marginFallback()throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,COMPACT_LIMIT+2,new Place(){public double x(int i){return i==1?32:192;}public double y(int i){return 32;}});
            UUID oracleDoc=seed(f.db,1,cluster(32,32));EditorStore.activate(f.db,oracleDoc,384L<<20,f.db.view(oracleDoc));
            NativeBridge.setCamera(0,0,1);byte[] oracle0=render();NativeBridge.setCamera(4,0,1);byte[] oracle4=render();
            f.activate(doc);f.ask(0,0);byte[] one=f.frame(1);verifyCharges(compactBytes(1));equal(oracle0,one,"exact fallback resident reference");
            long[] first=f.owner.review().counters();
            check(first[8]==1&&first[1]==0&&first[15]==24+332&&first[16]==1&&f.error.get()==null,"prefetch plan refusal must not decode or allocate dense margin");
            int count=f.reads.get();f.ask(4,0);equal(oracle4,f.frame(1),"moved fallback resident reference");check(f.reads.get()==count+1,"exact fallback has no fabricated coverage");
            f.ask(0,0);equal(one,f.frame(1),"fallback return");
            check(f.owner.review().counters()[8]==3&&f.owner.review().counters()[1]==0,"warm bounded inline replay");
            System.out.println("PASS optional dense margin rejected before materialization; exact fallback, no fabricated margin, warm exact recovery");
        }
    }
    static void dense(int n)throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,n,cluster(64,32));
            EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));byte[] reference=render();
            f.activate(doc);long t=System.nanoTime();f.ask(0,0);byte[] b=f.frame(1);
            equal(reference,b,"dense exact resident reference");
            verifyCharges(compactBytes(n));check(f.error.get()==null&&f.owner.review().counters()[8]==n&&f.owner.review().counters()[10]==0,"all dense strokes materialized without disk sidecars");
            check(NativeBridge.memory()[2]==0,"no resident meshes for dense cut");
            System.out.printf("PASS dense exact resident pixel parity groups=%d GPU bytes=%d complete_ms=%d hash/builds=%s%n",n,compactBytes(n),ms(t),Arrays.toString(f.owner.review().counters()));
            f.ask(1000,0);byte[] blank=f.frame(1);check(!Arrays.equals(b,blank),"dense nonempty pixels");verifyCharges(0);
        }
    }
    static UUID seedDensePair(DocumentDatabase db,int n,int clusters,double start){
        UUID doc=db.createDocument();int total=n*clusters;check(db.reserve(doc,total)==1,"dense pair IDs");
        db.commit(doc,0,1,total,total,w->{for(int i=1;i<=total;i++){
            int k=(i-1)%n,cluster=(i-1)/n;
            byte[] h=header();var color=ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN);
            color.putFloat(48,(k%7)/6f).putFloat(52,(k%11)/10f).putFloat(56,(k%13)/12f).putFloat(60,.25f);
            byte[] data=dot(start+1024.*cluster+48+(k%17),24+(k%11));
            w.insert(i,i-1,0,h,1,j->{check(j==0,"single chunk");return data;});
        }});return doc;
    }
    static void denseBoundary(boolean expanded)throws Exception{
        try(Fixture f=new Fixture()){
            int n=expanded?SpanPort.COMPLETE_PACKETS:COMPACT_LIMIT;
            long bytes=expanded?n*216L:compactBytes(n);
            if(expanded)check(bytes<=8L<<20&&bytes+216>8L<<20,"expanded fixture reaches the full available vertex ceiling");
            UUID doc=seedDensePair(f.db,n,2,0);
            UUID ref0=seedDensePair(f.db,n,1,0),ref1=seedDensePair(f.db,n,1,1024);
            EditorStore.activate(f.db,ref0,384L<<20,f.db.view(ref0));NativeBridge.setCamera(0,0,1);byte[] a=render();
            EditorStore.activate(f.db,ref1,384L<<20,f.db.view(ref1));NativeBridge.setCamera(1024,0,1);byte[] b=render();
            f.activate(doc);long t=System.nanoTime();
            if(expanded)f.askExpanded(0,0);else f.ask(0,0);
            equal(a,f.frame(1),"boundary first exact scene");verifyCharges(bytes);
            if(expanded)f.askExpanded(1024,0);else f.ask(1024,0);
            equal(b,f.frame(1),"boundary replacement exact scene");verifyCharges(bytes);
            if(expanded)f.askExpanded(0,0);else f.ask(0,0);
            equal(a,f.frame(1),"boundary return exact scene");verifyCharges(bytes);
            check(f.error.get()==null&&f.owner.review().counters()[8]==3L*n,"all boundary packets verified");
            long[] m=metrics();long[] mem=NativeBridge.memory(),wire=f.owner.review().counters(),point=f.db.spanPointCounters();
            check(wire[14]==0&&wire[15]==24+n*332L&&wire[16]==3,"native complete wire lease and retirement "+Arrays.toString(wire));
            check(point[0]==3L*n&&point[1]==3L*n&&point[2]==0&&point[3]==36,"one exact point SQL read per short stroke "+Arrays.toString(point));
            check(mem[6]>=2*bytes&&mem[6]<=16L<<20,"overlapping base GPU allocation: "+Arrays.toString(mem));
            System.out.printf("PASS %s dense boundary groups=%d actual_GPU_bytes=%d three exact pixel comparisons, GPU peak=%d viewport allocation peak=%d wire_peak=%d point_reads=%d fallback_chunk_reads=%d elapsed_ms=%d%n",
                    expanded?"expanded v2":"compact v3",n,bytes,mem[6],m[10],wire[15],point[0],point[2],ms(t));
        }
    }
    static byte[] pumpOrdered(Fixture f,int expected,int limit){return pumpOrdered(f,expected,limit,0);}
    static byte[] pumpOrdered(Fixture f,int expected,int limit,long minFrames){
        for(int i=0;i<limit;i++){
            while(!f.q.isEmpty())f.q.removeFirst().run();f.vc.frameStarted();byte[] b=render();int flags=NativeBridge.pagedFrameFlags();
            if((flags&512)!=0)f.vc.released();
            if((flags&255)==expected&&metrics()[14]>=minFrames){while(!f.q.isEmpty())f.q.removeFirst().run();return b;}
            check((flags&255)!=4&&f.error.get()==null,"ordered frame failure "+f.error.get()+" metrics="+Arrays.toString(metrics()));
        }throw new AssertionError("ordered target not reached "+NativeBridge.pagedFrameFlags());
    }
    static void overflow()throws Exception{
        try(Fixture f=new Fixture()){
            int n=COMPACT_LIMIT+1;
            UUID doc=seed(f.db,n+1,new Place(){public double x(int i){return i==1?32:1024;}public double y(int i){return 32;}});
            EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));NativeBridge.setCamera(1000,0,1);byte[] expected=render();
            f.activate(doc);f.ask(0,0);byte[] first=f.frame(1);verifyCharges(compactBytes(1));f.ask(1000,0);
            while(!f.q.isEmpty())f.q.removeFirst().run();equal(first,f.frame(2),"ordered prefix holds prior legal mapping");
            check(!NativeBridge.pagedInputReady(),"prefix not falsely complete");
            equal(expected,pumpOrdered(f,1,1000),"over-limit exact ordered production frame");
            check(f.error.get()==null&&metrics()[11]>0&&metrics()[12]<=32L<<20&&metrics()[14]>0,"ordered accounting and completion");
            f.ask(0,0);equal(first,f.frame(1),"return to vector scene");
            check(metrics()[11]==0,"ordered target retired on return to installed vector coverage");
            System.out.printf("PASS actual coordinator + native frame loop automatically recovers %,d-group overflow, preserves legal prior mapping and exact pixels, retires transient frame%n",n);
        }
    }
    static void orderedProduction(int requested)throws Exception{
        // Historical 40000 is now a compact workload. Preserve this ordered
        // campaign's intent by padding to the smallest genuine overflow.
        int n=Math.max(requested,COMPACT_LIMIT+1);
        try(Fixture f=new Fixture()){
            UUID doc=seedDensePair(f.db,n,1,0),oracleDoc=seedDensePair(f.db,n,1,0);EditorStore.activate(f.db,oracleDoc,384L<<20,f.db.view(oracleDoc));NativeBridge.setCamera(0,0,1);byte[] reference=render();
            NativeBridge.setCamera(1024,0,1);byte[] blank=render();NativeBridge.setCamera(0,0,1);
            NativeBridge.suspend(false);samples(81,20);byte[] preview=render();check(NativeBridge.end(81),"resident reference append");byte[] appended=render();
            long[] delta=StorePort.delta(oracleDoc.getMostSignificantBits(),oracleDoc.getLeastSignificantBits());check(delta!=null,"oracle pending canonical save");EditorStore.persist(f.db,oracleDoc,UUID.randomUUID(),delta);StorePort.ack();
            NativeBridge.suspend(true);f.activate(doc);f.ask(1024,0);equal(blank,f.frame(1),"initial complete vector");
            f.ask(0,0);while(!f.q.isEmpty())f.q.removeFirst().run();equal(blank,f.frame(2),"ordered prefix before supersession");
            check(metrics()[11]>0,"candidate exists");f.ask(1024,0);equal(blank,f.frame(1),"supersession back to vector");
            check(metrics()[11]==0&&metrics()[15]>0,"cancelled attachment retired");
            f.ask(0,0);long start=System.nanoTime();equal(reference,pumpOrdered(f,1,2000),"dense exact automatic production path");
            long[] m=metrics();check(m[11]>0&&m[12]<=32L<<20&&m[1]<=16L<<20&&m[10]<=16L<<20,"combined logical lanes");
            int reads=f.reads.get();f.ask(0,0);equal(reference,f.frame(1),"exact dense mapping reuse");check(f.reads.get()==reads,"exact same mapping does not requery");
            NativeBridge.suspend(false);samples(82,20);equal(preview,f.frame(1),"dense live preview exact");check(NativeBridge.end(82),"paged dense append");equal(appended,f.frame(1),"dense pending append exact");
            check(f.owner.drain()==2,"dense append durable");equal(appended,f.frame(1),"dense append after durable ack");
            long nextFrame=metrics()[14]+1;f.ask(0,0);equal(appended,pumpOrdered(f,1,2000,nextFrame),"dense recomposition exact append");
            check(NativeBridge.revision()==2,"dense revision");NativeBridge.suspend(true);check(f.owner.command(1,null,0)==0,"dense undo");
            equal(appended,f.frame(2),"dense deletion holds prior legal revision, never current");check(!NativeBridge.pagedInputReady(),"dense deletion not falsely current");
            check(f.owner.drain()==3,"dense undo durable");f.ask(0,0);equal(reference,pumpOrdered(f,1,2000),"dense recomposition exact undo");
            glClose();context();f.ask(0,0);equal(reference,pumpOrdered(f,1,2000),"dense context recreation exact");
            f.ask(1024,0);equal(blank,f.frame(1),"dense navigation return to empty vector");check(metrics()[11]==0,"dense context and frame resources retired");
            check(f.error.get()==null,"dense production failure "+f.error.get());
            System.out.printf("PASS actual ordered production requested=%d fixture=%d exact dense pixels, supersession, exact reuse, live preview, visible append, durable recomposition, undo held then exact, context recreate and vector return; ranges=%d frames=%d aborts=%d transient_peak=%d elapsed_ms=%d%n",requested,n,metrics()[13],metrics()[14],metrics()[15],metrics()[12],ms(start));
        }
    }
    static void corruption()throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,12,grid());f.activate(doc);f.ask(0,0);byte[] first=f.frame(1);
            // Close the lease and inject a corrupt derived rollback journal.
            f.vc.cancel();while(!f.q.isEmpty())f.q.removeFirst().run();f.owner.close();
            Path journal=f.derived.resolve(doc.toString()).resolve("pages.rollback");Files.write(journal,new byte[]{1,2,3,4});
            f.activate(doc);check(!Files.exists(journal),"validated source repairs corrupt derived journal");f.ask(0,0);equal(first,f.frame(1),"corruption repair exact pixels");
            // A malformed target must not erase the existing derived image.
            byte[] before=Files.readAllBytes(f.derived.resolve(doc.toString()).resolve("pages.bin"));
            try{f.owner.activate(UUID.randomUUID(),f.db.view(doc));throw new AssertionError("missing document accepted");}
            catch(RuntimeException expected){check(f.db.selected().equals(doc),"old selection");}
            check(Arrays.equals(before,Files.readAllBytes(f.derived.resolve(doc.toString()).resolve("pages.bin"))),"bad target did not reset valid derived data");
            System.out.println("PASS corrupt derived rollback recovery only after validated canonical source, exact reopened pixels, failed target preserves prior selection/index");
        }
    }
    static void largeReplacement(int n)throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,n,grid());
            UUID ref=seed(f.db,2,new Place(){public double x(int i){return i==1?96:32;}public double y(int i){return 32;}});
            EditorStore.activate(f.db,ref,384L<<20,f.db.view(ref));byte[] expected=render();
            f.activate(doc);f.ask(0,0);byte[] first=f.frame(1);
            check(!Arrays.equals(expected,first),"reference must include new ink");
            f.vc.cancel();while(!f.q.isEmpty())f.q.removeFirst().run();f.owner.close();
            // Commit with no derived lease (simulates canonical commit followed by
            // process death before local derived publication). Old image remains.
            long id=f.db.reserve(doc,1);byte[] h=header(),raw=dot(96,32);
            f.db.commit(doc,1,id,n,n+1L,w->w.insert(id,0,1,h,1,k->raw));
            long t=System.nanoTime();f.activate(doc);long open=ms(t);
            long[] c=f.owner.review().counters();
            check(c[0]==1&&c[7]<=32L<<20,"large replacement bounded scratch: "+Arrays.toString(c));
            f.ask(0,0);equal(expected,f.frame(1),"large canonical replacement exact pixels");
            f.activate(doc);check(f.owner.review().counters()[0]==0,"large replacement durable reopen");f.ask(0,0);equal(expected,f.frame(1),"large replacement warm pixels");
            System.out.printf("PASS populated adaptive-quota replacement n=%d recovery_ms=%d peak_reserved=%d peak_allocated=%d quota_refusals=%d discards=%d exact pixels and durable reopen%n",n,open,c[6],c[11],c[12],c[13]);
        }
    }
    // Same canonical geometry and paint order, actual resident reference.
    // No resident geometry remains when the private ordered frame is drawn.
    static void orderedDense(int n)throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,n,cluster(32,32));
            EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));NativeBridge.setCamera(0,0,1);byte[] reference=render();
            f.activate(doc);byte[] old=render();check(NativeBridge.memory()[2]==0,"ordered no resident meshes");long rev=NativeBridge.revision();
            var intent=new ViewportCoordinator.Intent(doc,rev,f.scene,++camera,NativeBridge.pagedContextGeneration(),0,0,1,128,64);
            check(orderedBegin(rev,0,0,1),"ordered attachment admission");long t=System.nanoTime();long pages;
            try{
                pages=f.owner.review().visitOrdered(intent,()->false,wire->{check(orderedPage(wire),"ordered private page");});
                equal(old,pixels(),"private ordered composition did not change default framebuffer");
                check(orderedPresent(),"ordered complete presentation");equal(reference,pixels(),"ordered exact resident RGBA");
                long[] m=orderedMetrics();check(m[0]<=32L<<20&&m[2]==216L*n&&m[3]==pages&&m[4]==n,"ordered exact resource/count metrics "+Arrays.toString(m));
                System.out.printf("PASS ordered complete dense n=%d pages=%d vertex_bytes=%d attachment_bytes=%d ms=%d%n",n,pages,m[2],m[0],ms(t));
            }finally{orderedDiscard();}
            check(orderedMetrics()[0]==0,"ordered release");
            // Cancellation after valid pages cannot publish a partial target.
            check(orderedBegin(rev,0,0,1),"ordered cancel begin");AtomicInteger delivered=new AtomicInteger();boolean rejected=false;
            try{f.owner.review().visitOrdered(intent,()->delivered.get()>=2,wire->{check(orderedPage(wire),"cancel prefix page");delivered.incrementAndGet();});}
            catch(IllegalStateException expected){rejected=true;}finally{orderedDiscard();}
            check(rejected&&delivered.get()==2,"ordered late cancellation");equal(reference,pixels(),"cancel preserves prior framebuffer");
            check(orderedMetrics()[0]==0,"cancel resource release");
        }
    }
    static void orderedExchange(int n)throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,n,cluster(32,32));EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));
            NativeBridge.setCamera(0,0,1);byte[] reference=render();f.activate(doc);byte[] old=render();
            long rev=NativeBridge.revision();check(NativeBridge.memory()[2]==0,"no resident meshes");
            var intent=new ViewportCoordinator.Intent(doc,rev,f.scene,++camera,NativeBridge.pagedContextGeneration(),0,0,1,128,64);
            orderedExchangeReset();long serial=SpanPort.exchangeRequest(intent.doc().getMostSignificantBits(),intent.doc().getLeastSignificantBits(),intent.revision(),intent.scene(),intent.camera(),intent.context(),intent.x(),intent.y(),intent.zoom(),intent.width(),intent.height());long pages=0,t=System.nanoTime();
            try{
                while(true){
                    int r=f.owner.review().stageOrderedSlice(intent,serial,()->false);
                    check(r==SpanPort.MORE||r==SpanPort.READY,"range stage");
                    if(pages==0){check(orderedExchangeAdvance(0)==1,"zero credit retains claim");check(orderedExchangeAdvance(4096)==1,"bounded partial upload");equal(old,pixels(),"no partial pixels");}
                    int progress=orderedExchangeAdvance(1<<20);
                    while(progress==1){equal(old,pixels(),"upload pending private");progress=orderedExchangeAdvance(1<<20);}
                    if(r==SpanPort.READY){check(progress==6,"terminal commit");break;}
                    check(progress==5,"range consumed without committing");++pages;
                    equal(old,pixels(),"complete prefix private");
                    check(pages<=n,"range count bound");
                }
                equal(reference,pixels(),"ordered exchange exact resident pixels");
                long[] m=orderedExchangeMetrics();check(m[0]==0&&m[1]<=8L<<20&&m[2]==216L*n&&m[3]<=32L<<20&&m[4]==pages&&m[5]==n,"ordered exchange metrics "+Arrays.toString(m));
                System.out.printf("PASS ordered GL exchange n=%d pages=%d total_vertex_bytes=%d peak_range_GPU=%d attachment_bytes=%d ms=%d%n",n,pages,m[2],m[1],m[3],ms(t));
                orderedExchangeReset();serial=SpanPort.exchangeRequest(intent.doc().getMostSignificantBits(),intent.doc().getLeastSignificantBits(),intent.revision(),intent.scene(),intent.camera(),intent.context(),intent.x(),intent.y(),intent.zoom(),intent.width(),intent.height());
                check(f.owner.review().stageOrderedSlice(intent,serial,()->false)==SpanPort.MORE,"cancel stage prefix");
                check(orderedExchangeAdvance(1<<20)==5,"prefix private");SpanPort.exchangeCancel();
                check(orderedExchangeAdvance(1<<20)==0,"cancelled composition discarded");SpanPort.exchangeCollect();
                equal(reference,pixels(),"cancellation retains complete output");check(orderedExchangeMetrics()[0]==0&&orderedExchangeMetrics()[3]==0,"cancel releases range and FBO");
            }finally{orderedExchangeReset();SpanPort.exchangeCancel();SpanPort.exchangeCollect();}
        }
    }
    static UUID seedOrderedSplit(DocumentDatabase db){return seedOrderedSplit(db,0);}
    static UUID seedOrderedSplit(DocumentDatabase db,int dots){
        final int[] ids={dots+5,dots+2,dots+4,dots+1,dots+3};UUID doc=db.createDocument();check(db.reserve(doc,dots+ids.length)==1,"split ids");
        db.commit(doc,0,dots==0?ids[0]:1,ids[ids.length-1],dots+ids.length,w->{
            for(int i=1;i<=dots;i++){byte[] h=header(),data=dot(48+i%17,24+i%11);w.insert(i,i-1,0,h,1,k->data);}
            for(int j=0;j<ids.length;j++){
            final int n=j==1||j==3?4097:128;
            ByteBuffer h=ByteBuffer.wrap(header()).order(ByteOrder.LITTLE_ENDIAN);
            h.putFloat(48,.13f+j*.15f).putFloat(52,.8f-j*.12f).putFloat(56,.22f+j*.1f).putFloat(60,.23f+j*.1f);
            h.putDouble(64,j%2==0?0.:3.25).putDouble(72,j%2==0?0.:-2.5);
            ByteBuffer data=ByteBuffer.allocate(n*36).order(ByteOrder.LITTLE_ENDIAN);
            for(int k=0;k<n;k++){
                double u=k/(double)(n-1),a=u*6.283185307179586*(j+1)*5;
                data.putDouble(60+45*Math.cos(a)).putDouble(32+24*Math.sin(a*1.2)+j*.5)
                    .putDouble(1+k*.008).putFloat(.2f+.7f*(float)(.5+.5*Math.sin(a*.73))).putFloat(0).putFloat(0);
            }
            byte[] raw=data.array();w.insertAfter(ids[j],j==0?dots:ids[j-1],h.array(),n,o->Arrays.copyOfRange(raw,o*DocumentDatabase.CHUNK_BYTES,Math.min(raw.length,(o+1)*DocumentDatabase.CHUNK_BYTES)));
        }});return doc;
    }
    static void orderedSplit()throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seedOrderedSplit(f.db);EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));
            double[][] views={{0,0,1},{20,12,2},{-50,-40,.5},{42,17,4}};
            List<byte[]> oracle=new ArrayList<>();for(var v:views){NativeBridge.setCamera(v[0],v[1],v[2]);oracle.add(render());}
            f.activate(doc);byte[] old=render();check(NativeBridge.memory()[2]==0,"split no resident meshes");long rev=NativeBridge.revision();
            int comparisons=0,failedReference=0;long totalPages=0;
            for(int i=0;i<views.length;i++){
                var v=views[i];var intent=new ViewportCoordinator.Intent(doc,rev,f.scene,++camera,NativeBridge.pagedContextGeneration(),v[0],v[1],v[2],128,64);
                NativeBridge.setCamera(v[0],v[1],v[2]);f.vc.request(intent);
                byte[] regular=f.frame(1);equal(oracle.get(i),regular,"regular complete viewport split reference view "+i);old=regular;
                // Isolate FBO format from multi-range accumulation.
                var full=f.owner.review().completeViewport(f.scene,intent.camera(),intent.context(),intent.minX(),intent.minY(),intent.maxX(),intent.maxY(),()->false);
                byte[] fullBytes=new byte[full.packets().remaining()];full.packets().get(fullBytes);
                check(orderedBegin(rev,v[0],v[1],v[2]),"whole FBO begin");
                byte[] whole;
                try{check(orderedWhole(fullBytes)&&orderedPresent(),"whole FBO draw");whole=pixels();}finally{orderedDiscard();}
                if(!Arrays.equals(regular,whole)){int count=0,max=0;for(int k=0;k<whole.length;k++){int diff=Math.abs((regular[k]&255)-(whole[k]&255));if(diff>0){++count;max=Math.max(max,diff);}}
                    ++failedReference;System.out.printf("FAIL whole FBO vs resident view %d differences=%d max=%d%n",i,count,max);}
                old=whole;
                check(orderedBegin(rev,v[0],v[1],v[2]),"split begin");
                try{
                    long pages=f.owner.review().visitOrdered(intent,()->false,wire->{check(orderedPage(wire),"split private page");});
                    equal(old,pixels(),"split default framebuffer unchanged");check(orderedPresent(),"split complete presentation");
                    byte[] actual=pixels();if(!Arrays.equals(oracle.get(i),actual)){
                        for(int k=0;k<actual.length;k++)if(actual[k]!=oracle.get(i)[k])System.out.printf("DIFF pixel=%d,%d channel=%d oracle=%d actual=%d%n",(k/4)%128,k/512,k%4,oracle.get(i)[k]&255,actual[k]&255);
                    }
                    equal(whole,actual,"split vs whole FBO coverage view "+i);old=actual;++comparisons;totalPages+=pages;
                    check(orderedMetrics()[4]<=5,"split one resolve per stroke");
                }finally{orderedDiscard();}
            }
            System.out.printf("PASS ordered split vs whole FBO, translucent curved strokes, shuffled paint order, variable pressure, translated geometry: %d exact frames, %d pages%n",comparisons,totalPages);
            check(failedReference==0,"exact resident reference required: "+failedReference+" FBO mismatch views");
        }
    }
    static void orderedMixedOverflow()throws Exception{
        try(Fixture f=new Fixture()){
            int n=SpanPort.COMPLETE_PACKETS+164; // Expanded cap exceeded even before the ineligible multi-chord strokes.
            UUID doc=seedOrderedSplit(f.db,n);EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));
            NativeBridge.setCamera(0,0,1);byte[] reference=render();f.activate(doc);f.ask(0,0);long t=System.nanoTime();
            equal(reference,pumpOrdered(f,1,2000),"actual over-budget mixed curved and dot viewport");
            long[] m=metrics();check(m[14]==1&&m[13]>n/128&&m[11]>0&&m[12]<=32L<<20&&m[10]<=16L<<20,"mixed ordered resource bounds");
            f.ask(1024,0);f.frame(1);check(metrics()[11]==0,"mixed retirement");
            System.out.printf("PASS actual ordered mixed overflow: %d dots + 5 curved strokes (2 x 4097, 3 x 128), exact resident RGBA, ranges=%d transient_peak=%d elapsed_ms=%d%n",n,m[13],m[12],ms(t));
        }
    }
    static void longPen(int id){check(NativeBridge.begin(id,2),"long pen begin");for(int i=0;i<6000;i++)check(NativeBridge.sample(id,15+(i%80)*1.1,32+8*Math.sin(i*.15),1+i*.008,.6f,0,0),"long pen sample "+i);}
    static void combinedUpload()throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=seed(f.db,6000,cluster(32,32)),oracle=seed(f.db,6000,cluster(32,32));
            EditorStore.activate(f.db,oracle,384L<<20,f.db.view(oracle));NativeBridge.suspend(false);
            longPen(61);byte[] preview=render();check(NativeBridge.end(61),"resident seal");byte[] accepted=render();
            long[] delta=StorePort.delta(oracle.getMostSignificantBits(),oracle.getLeastSignificantBits());check(delta!=null,"resident delta");EditorStore.persist(f.db,oracle,UUID.randomUUID(),delta);StorePort.ack();
            NativeBridge.suspend(true);f.activate(doc);f.ask(0,0);f.frame(1);NativeBridge.suspend(false);
            long before=metrics()[16];longPen(62);equal(preview,f.frame(1),"bounded live preview parity");check(metrics()[16]>before,"live upload deferred");
            check(NativeBridge.end(62),"paged seal");equal(accepted,f.frame(1),"bounded completed overlay parity");
            check(f.owner.drain()==2,"save long ink");f.ask(0,0);
            equal(accepted,f.frame(1),"base plus long ink publication");
            for(int i=0;i<16;i++){while(!f.q.isEmpty())f.q.removeFirst().run();f.vc.frameStarted();render();if((NativeBridge.pagedFrameFlags()&512)!=0)f.vc.released();}
            equal(accepted,pixels(),"settled combined frame");long[] m=metrics();check(m[3]<=1<<20&&m[17]==0,"shared transfer cap "+Arrays.toString(m));
            System.out.println("PASS 6000-sample coalesced live ink and base scene, exact preview/seal/settled pixels, combined transfer cap: "+Arrays.toString(m));
        }
    }
    static void orderedBudget(){
        check(glOpenSized(2880,1800),"tablet sized EGL pbuffer");NativeBridge.contextCreated();NativeBridge.resizeViewport(2880,1800);
        try{long[] m=orderedBudgetProbe();check(m[0]==1&&m[1]==0&&m[2]==1&&m[3]==0&&m[4]>=2880L*1800*4&&m[4]<=32L<<20&&m[5]==m[4]&&m[6]==0&&m[7]==m[4]&&m[8]==0,"tablet-size attachment admission "+Arrays.toString(m));
            System.out.println("PASS real 2880x1800 EGL pbuffer: shared transient lane admits first, refuses overlapping full target, releases, readmits and returns to zero requested bytes "+Arrays.toString(m));}
        finally{glClose();}
    }
    public static void main(String[] args)throws Exception{
        check(!NativeBridge.canPreparePaged(64L<<20)&&NativeBridge.canPreparePaged(384L<<20),"logical preparation preflight");
        switch(args.length==0?"focused":args[0]){
            case "focused" -> {marginFallback();corruption();}
            case "all" -> {marginFallback();corruption();scale(1000);scale(10000);scale(100000);dense(4100);overflow();mixed(1000);}
            case "mixed" -> mixed(args.length>1?Integer.parseInt(args[1]):1000);
            case "scale" -> scale(Integer.parseInt(args[1]));
            case "dense" -> dense(args.length>1?Integer.parseInt(args[1]):4100);
            case "overflow" -> overflow();
            case "boundary" -> {denseBoundary(false);denseBoundary(true);overflow();}
            case "closure" -> {marginFallback();corruption();scale(1000);scale(10000);scale(100000);denseBoundary(false);denseBoundary(true);overflow();mixed(30000);}
            case "ordered" -> orderedDense(Integer.parseInt(args[1]));
            case "ordered-exchange" -> orderedExchange(Integer.parseInt(args[1]));
            case "ordered-split" -> orderedSplit();
            case "ordered-production" -> orderedProduction(Integer.parseInt(args[1]));
            case "ordered-mixed-overflow" -> orderedMixedOverflow();
            case "ordered-budget" -> orderedBudget();
            case "combined-upload" -> combinedUpload();
            case "replacement" -> largeReplacement(Integer.parseInt(args[1]));
            default -> throw new IllegalArgumentException("unknown campaign");
        }
    }
}
