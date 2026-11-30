package com.infinipaint.storage;

import com.infinipaint.demo.NativeBridge;
import java.nio.file.*;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.*;

final class StageAHostTest {
    static {System.loadLibrary("ip_tablet");}
    static native boolean glOpen();
    static native void glClose();
    static native byte[] pixels();
    static native boolean vectorLiveProbe(int phase);
    static native boolean vectorConsumer(boolean enable);
    static native long vectorGeneration();
    static native boolean vectorInvalidate();
    static native boolean vectorAcquire(long hi,long lo,long scene,long generation,long serial,long revision,double left,double top,double right,double bottom);
    static native boolean vectorAck();
    static native void vectorRelease();
    static native long[] vectorFrameInfo();
    static native long vectorMeshBytes();
    static void check(boolean ok,String label){if(!ok)throw new AssertionError(label);}
    static void equal(byte[] a,byte[] b,String label){check(a!=null&&b!=null,label+" readback");int n=0,delta=0;for(int i=0;i<a.length;i++)if(a[i]!=b[i]){n++;delta=Math.max(delta,Math.abs((a[i]&255)-(b[i]&255)));}check(n==0,label+" differences="+n+" max="+delta);}
    static void samples(int id,int y){check(NativeBridge.begin(id,2),"pen begin "+id);for(int i=0;i<20;i++)check(NativeBridge.sample(id,15+i*4,y+Math.sin(i*.35)*6,1+i*.008,.4f+i*.02f,0,0),"pen sample "+i);}
    static void stroke(int id,int y){samples(id,y);check(NativeBridge.end(id),"pen seal "+id);}
    static byte[] render(){NativeBridge.render(2);byte[] b=pixels();check(b!=null,"pixel readback");return b;}
    static void context(){check(glOpen(),"EGL context");NativeBridge.contextCreated();NativeBridge.resizeViewport(128,64);NativeBridge.setCamera(0,0,1);}
    static long camera;
    static void request(ViewportCoordinator vc,UUID doc,long rev,long scene,double x){vc.request(new ViewportCoordinator.Intent(doc,rev,scene,++camera,NativeBridge.pagedContextGeneration(),x,0,1,128,64));}
    static byte[] pump(ViewportCoordinator vc,ArrayDeque<Runnable> queue,int expected){for(int i=0;i<500;i++){
        while(!queue.isEmpty())queue.removeFirst().run();vc.frameStarted();byte[] b=render();int flags=NativeBridge.pagedFrameFlags();if((flags&512)!=0)vc.released();if((flags&255)==expected){while(!queue.isEmpty())queue.removeFirst().run();return b;}
    }throw new AssertionError("frame state not reached "+expected+" got "+NativeBridge.pagedFrameFlags());}
    static boolean acquire(VectorScenePort.Base b,long generation){var w=b.window();return vectorAcquire(b.doc().getMostSignificantBits(),b.doc().getLeastSignificantBits(),b.scene(),generation,b.serial(),b.revision(),w.left(),w.top(),w.right(),w.bottom());}
    static final class BaseSink implements VectorScenePort.Sink {
        long groups,packets;boolean staging;
        public void begin(VectorScenePort.Base b){check(!staging,"private base staging");staging=true;groups=packets=0;}
        public void group(java.nio.ByteBuffer b){check(staging&&b.isReadOnly(),"base group");groups++;packets+=b.getInt(28);}
        public void seal(VectorScenePort.Base b,long g,long p){check(staging&&g==groups&&p==packets,"source-complete base");staging=false;}
        public void abort(VectorScenePort.Base b){staging=false;}
    }
    static VectorScenePort.Base prepare(PagedSession owner,UUID doc,long scene,long revision,BaseSink sink){
        var w=new VectorScenePort.Window(-100,-100,500,500);var req=owner.vectorPort().request(doc,scene,revision,w);
        var prepared=owner.prepareVector(req,w,()->false,sink);check(prepared.base()!=null,"source receipt "+prepared.result());return prepared.base();
    }
    static void ackRelease(){check(vectorAck(),"simulated complete consumer ack");check(!vectorAck(),"duplicate ack rejected");vectorRelease();NativeBridge.collectPaged();}
    static void vectorFoundation()throws Exception{
        Path tmp=Files.createTempDirectory("ip-vector-foundation-");
        NativeBridge.suspend(true);check(vectorConsumer(true),"select vector-only before activation");long gen=vectorGeneration();check(gen>0,"backend generation");
        NativeBridge.resizeViewport(128,64);NativeBridge.setCamera(0,0,1);NativeBridge.setSmoothingPreset(1);
        try(DocumentDatabase db=DocumentDatabase.open(tmp.resolve("canonical.sqlite").toFile(),true)){
            UUID doc=db.createDocument();PagedSession owner=new PagedSession(db,tmp.resolve("derived").toFile(),384L<<20);
            long scene=owner.activate(doc,db.view(doc)).scene();var sink=new BaseSink();var base0=prepare(owner,doc,scene,0,sink);
            check(!NativeBridge.pagedInputReady(),"source completion not presentation");NativeBridge.render(2);check(!NativeBridge.pagedInputReady(),"old GLES cannot acknowledge vector mode");
            check(!acquire(base0,gen+1),"foreign backend generation");
            check(!acquire(new VectorScenePort.Base(UUID.randomUUID(),scene,0,base0.window(),base0.serial()),gen),"foreign document");
            check(!acquire(new VectorScenePort.Base(doc,scene+1,0,base0.window(),base0.serial()),gen),"foreign activation");
            check(!acquire(new VectorScenePort.Base(doc,scene,1,base0.window(),base0.serial()),gen),"not-durable base");
            check(!acquire(new VectorScenePort.Base(doc,scene,0,new VectorScenePort.Window(0,0,10,10),base0.serial()),gen),"uncovered camera");
            check(acquire(base0,gen),"complete empty base lease");check(!acquire(base0,gen),"one frame reader");ackRelease();check(NativeBridge.pagedInputReady(),"consumer acknowledgement admits pen");
            NativeBridge.suspend(false);check(NativeBridge.begin(9,2),"vector pen begin");
            for(int i=0;i<64;i++)check(NativeBridge.sample(9,20+i*.8,24+6*Math.sin(i*.17),1+i*.005,.3f+.5f*(float)Math.abs(Math.sin(i*.13)),0,0),"vector sample "+i);
            check(vectorMeshBytes()==0,"no active legacy mesh/point capacity");check(acquire(base0,gen),"combined active frame");long[] parked=vectorFrameInfo();check(parked[3]>0&&parked[4]==1&&parked[5]==1&&parked[2]==0,"active curve snapshot");
            for(int i=64;i<128;i++)check(NativeBridge.sample(9,20+i*.8,24+6*Math.sin(i*.17),1+i*.005,.3f+.5f*(float)Math.abs(Math.sin(i*.13)),0,0),"more vector samples");
            check(vectorFrameInfo()[3]==parked[3]&&vectorFrameInfo()[11]==parked[11],"parked live prefix immutable");check(!acquire(base0,gen),"parked reader bound");
            check(vectorMeshBytes()==0&&NativeBridge.end(9),"seal canonical without meshes");check(!vectorAck(),"obsolete pen-up lease cannot ack");vectorRelease();check(vectorMeshBytes()==0,"no pending meshes");
            check(acquire(base0,gen),"base + pending append");long[] append=vectorFrameInfo();check(append[1]==1&&append[2]==1&&append[5]==0&&append[6]==128&&append[12]>parked[3]&&append[13]>0&&append[14]==1&&append[15]==1,"exactly one pending canonical stroke with adoptable sealed curves");ackRelease();
            check(owner.drain()==1,"durable append");check(acquire(base0,gen)&&vectorFrameInfo()[2]==1,"SQL ack cannot retire visible suffix");vectorRelease();
            var base1=prepare(owner,doc,scene,1,sink);check(sink.groups>0&&sink.packets==128,"actual saved stroke source packet stream");
            check(acquire(base1,gen),"new durable base + live");NativeBridge.setCamera(10,0,1);check(!vectorAck(),"obsolete mapping proof refused");vectorRelease();
            check(acquire(base1,gen),"covered camera new frame");ackRelease();check(!acquire(base0,gen),"retirement never regresses base");
            check(acquire(base1,gen)&&vectorFrameInfo()[2]==0&&vectorFrameInfo()[0]==1,"pending retired only at complete base revision");
            check(vectorInvalidate()&&!vectorAck(),"resource loss invalidates parked acknowledgement");vectorRelease();check(!acquire(base1,gen),"old generation refused");gen=vectorGeneration();
            owner.vectorPort().invalidate();base1=prepare(owner,doc,scene,1,sink);check(acquire(base1,gen),"recreated base");ackRelease();
            NativeBridge.suspend(true);check(owner.command(3,null,0)==0,"Clear");check(acquire(base1,gen)&&vectorFrameInfo()[7]==1,"clear exact suffix");ackRelease();check(owner.drain()==2,"clear durable");
            var base2=prepare(owner,doc,scene,2,sink);check(acquire(base2,gen),"cleared base");ackRelease();check(owner.command(1,null,0)==0,"undo Clear");check(!acquire(base2,gen),"nonappend barrier blocks stale base");check(owner.drain()==3,"undo durable");
            var base3=prepare(owner,doc,scene,3,sink);check(acquire(base3,gen),"restored base");ackRelease();check(vectorMeshBytes()==0,"vector-only no legacy meshes after edits");
            UUID other=db.createDocument();long next=owner.activate(other,db.view(other)).scene();check(!acquire(base3,gen),"old activation rejected");var otherBase=prepare(owner,other,next,0,sink);check(acquire(otherBase,gen),"other document base");ackRelease();owner.close();
            check(vectorConsumer(false),"deselect after close");
        }finally{vectorRelease();try(var paths=Files.walk(tmp)){for(Path p:paths.sorted(Comparator.reverseOrder()).toList())Files.deleteIfExists(p);}}
        System.out.println("PASS actual SQLite source receipt + native vector-only capture + unified base/live lease: 128 samples, zero legacy mesh capacities, one reader, stale proofs rejected, SQL ack not retirement, Clear/undo/switch/resource loss; host simulated presentation acknowledgement only");
    }
    public static void main(String[] args)throws Exception{
        if(args.length>0&&args[0].equals("vector-foundation")){vectorFoundation();return;}
        Path tmp=Files.createTempDirectory("ip-stage-a-");
        context();NativeBridge.setSmoothingPreset(1);NativeBridge.suspend(false);
        byte[] blank=render();samples(1,22);byte[] liveOne=render();check(NativeBridge.end(1),"resident end");byte[] one=render();stroke(2,25);byte[] two=render();check(!Arrays.equals(blank,one)&&!Arrays.equals(one,two),"nonempty resident oracle");
        try(DocumentDatabase db=DocumentDatabase.open(tmp.resolve("canonical.sqlite").toFile(),true)){
            UUID doc=db.createDocument();PagedSession owner=new PagedSession(db,tmp.resolve("derived").toFile(),384L<<20);
            NativeBridge.suspend(true);var activation=owner.activate(doc,db.view(doc));NativeBridge.suspend(false);
            ArrayDeque<Runnable> queue=new ArrayDeque<>();AtomicReference<Throwable> failure=new AtomicReference<>();
            ViewportCoordinator vc=new ViewportCoordinator(queue::add,owner::review,()->{},failure::set,NativeBridge::collectPaged);
            request(vc,doc,0,activation.scene(),0);equal(blank,pump(vc,queue,1),"empty activation");
            samples(3,22);equal(liveOne,pump(vc,queue,1),"live ink exact");check(vectorLiveProbe(0),"backend-neutral stable curve publication");
            for(int i=20;i<40;i++)check(NativeBridge.sample(3,15+i*4,22+Math.sin(i*.35)*6,1+i*.008,.6f,0,0),"grow live vector prefix");
            check(vectorLiveProbe(1),"parked immutable curve prefix");NativeBridge.cancel(3);check(vectorLiveProbe(3),"cancel vector publication");equal(blank,pump(vc,queue,1),"cancel visible prefix");check(NativeBridge.revision()==0&&owner.drain()==0,"cancel no edit");samples(3,22);equal(liveOne,pump(vc,queue,1),"live ink after cancel");check(vectorLiveProbe(0),"vector publication after cancel");check(NativeBridge.end(3),"paged end");check(vectorLiveProbe(2),"atomic canonical pending ink handoff");
            System.out.println("PASS backend-independent native live curve prefix and canonical pending handoff, parked reader survives append/cancel/commit");equal(one,pump(vc,queue,1),"append visible before save");check(NativeBridge.revision()==1,"visible revision");
            check(owner.drain()==1,"durable first pen");equal(one,pump(vc,queue,1),"append retained after SQL ack");request(vc,doc,1,activation.scene(),0);equal(one,pump(vc,queue,1),"append retirement after GL proof");
            // Hold an actual native canonical callback while a separate ink lane seals.
            CountDownLatch started=new CountDownLatch(1),done=new CountDownLatch(1);AtomicReference<Throwable> penFailure=new AtomicReference<>();AtomicInteger polls=new AtomicInteger();AtomicBoolean concurrent=new AtomicBoolean();
            Thread pen=new Thread(()->{try{check(started.await(5,TimeUnit.SECONDS),"query entered");stroke(4,25);}catch(Throwable t){penFailure.set(t);}finally{done.countDown();}});pen.start();
            owner.review().completeViewport(activation.scene(),++camera,NativeBridge.pagedContextGeneration(),0,0,128,64,()->{if(polls.incrementAndGet()==5){started.countDown();try{concurrent.set(done.await(3,TimeUnit.SECONDS));}catch(InterruptedException e){Thread.currentThread().interrupt();throw new AssertionError(e);}}return false;});pen.join(5000);check(concurrent.get()&&!pen.isAlive()&&penFailure.get()==null,"pen must not wait for canonical query: "+penFailure.get());
            equal(two,pump(vc,queue,1),"concurrent pen overlay");check(owner.drain()==2,"durable second pen");request(vc,doc,2,activation.scene(),0);equal(two,pump(vc,queue,1),"two streamed strokes");
            NativeBridge.suspend(true);check(owner.command(1,null,0)==0,"undo append");equal(one,pump(vc,queue,1),"undo tombstone before durable");check(owner.drain()==3,"undo durable");request(vc,doc,3,activation.scene(),0);equal(one,pump(vc,queue,1),"undo streamed");
            check(owner.command(2,null,0)==0,"redo append");equal(one,pump(vc,queue,2),"restore holds known frame");check(owner.drain()==4,"redo durable");request(vc,doc,4,activation.scene(),0);equal(two,pump(vc,queue,1),"redo streamed");NativeBridge.suspend(false);
            NativeBridge.setCamera(1000,0,1);equal(two,pump(vc,queue,2),"disjoint camera holds old mapping");request(vc,doc,4,activation.scene(),1000);equal(blank,pump(vc,queue,1),"new empty viewport");NativeBridge.setCamera(0,0,1);request(vc,doc,4,activation.scene(),0);equal(two,pump(vc,queue,1),"return camera");
            NativeBridge.suspend(true);try{owner.activate(UUID.randomUUID(),db.view(doc));throw new AssertionError("missing doc accepted");}catch(RuntimeException expected){check(db.selected().equals(doc),"failed switch selection");}request(vc,doc,4,activation.scene(),0);equal(two,pump(vc,queue,1),"failed switch old ink");
            check(owner.command(3,null,0)==0,"Clear");equal(blank,pump(vc,queue,1),"Clear tombstone before durable");check(owner.drain()==5,"Clear durable");request(vc,doc,5,activation.scene(),0);equal(blank,pump(vc,queue,1),"Clear streamed");
            check(owner.command(1,null,0)==0,"undo Clear");check(owner.drain()==6,"undo Clear durable");request(vc,doc,6,activation.scene(),0);equal(two,pump(vc,queue,1),"undo Clear streamed");
            check(owner.command(4,new double[]{15,25},0)==0,"exact eraser");check(NativeBridge.revision()==7,"eraser changed revision");equal(one,pump(vc,queue,1),"eraser tombstone before durable");check(owner.drain()==7,"eraser durable");request(vc,doc,7,activation.scene(),0);equal(one,pump(vc,queue,1),"eraser streamed");
            check(owner.command(1,null,0)==0,"undo eraser");check(owner.drain()==8,"undo eraser durable");request(vc,doc,8,activation.scene(),0);equal(two,pump(vc,queue,1),"undo eraser streamed");
            glClose();context();request(vc,doc,8,activation.scene(),0);equal(two,pump(vc,queue,1),"context recreation");
            UUID other=db.createDocument();var next=owner.activate(other,db.view(other));request(vc,other,0,next.scene(),0);equal(blank,pump(vc,queue,1),"switch empty doc");
            NativeBridge.suspend(false);for(int i=0;i<32;i++)stroke(100+i,10+i);
            check(!NativeBridge.begin(999,2),"32 pending slots reject further admission");byte[] full=pump(vc,queue,1);check(!Arrays.equals(full,blank),"pending ink stress witness");
            check(owner.drain()==32,"32 durable FIFO appends");check(!NativeBridge.begin(999,2),"SQL ack cannot retire unpresented overlay");equal(full,pump(vc,queue,1),"32 pending after durable ack");
            request(vc,other,32,next.scene(),0);equal(full,pump(vc,queue,1),"32 overlays retired after exact GPU scene");check(NativeBridge.begin(999,2),"admission resumes after GL proof");NativeBridge.cancel(999);NativeBridge.suspend(true);
            var back=owner.activate(doc,db.view(doc));request(vc,doc,8,back.scene(),0);equal(two,pump(vc,queue,1),"switch back exact");
            vc.cancel();while(!queue.isEmpty())queue.removeFirst().run();owner.close();check(failure.get()==null,"viewport failure: "+failure.get());
        }finally{glClose();try(var paths=Files.walk(tmp)){for(Path p:paths.sorted(Comparator.reverseOrder()).toList())Files.deleteIfExists(p);}}
        System.out.println("PASS real production JNI pen -> paged owner -> SQLite -> coordinator -> GL: pending append parity, nonblocking pen during pinned read, live/cancel, undo/redo/Clear/eraser, coverage hold, failed switch, context recreation, 32-slot admission/backpressure and recovery, exact reopen");
    }
}
