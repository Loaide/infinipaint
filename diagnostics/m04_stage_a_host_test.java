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
    public static void main(String[] args)throws Exception{
        Path tmp=Files.createTempDirectory("ip-stage-a-");
        context();NativeBridge.setSmoothingPreset(1);NativeBridge.suspend(false);
        byte[] blank=render();samples(1,22);byte[] liveOne=render();check(NativeBridge.end(1),"resident end");byte[] one=render();stroke(2,25);byte[] two=render();check(!Arrays.equals(blank,one)&&!Arrays.equals(one,two),"nonempty resident oracle");
        try(DocumentDatabase db=DocumentDatabase.open(tmp.resolve("canonical.sqlite").toFile(),true)){
            UUID doc=db.createDocument();PagedSession owner=new PagedSession(db,tmp.resolve("derived").toFile(),384L<<20);
            NativeBridge.suspend(true);var activation=owner.activate(doc,db.view(doc));NativeBridge.suspend(false);
            ArrayDeque<Runnable> queue=new ArrayDeque<>();AtomicReference<Throwable> failure=new AtomicReference<>();
            ViewportCoordinator vc=new ViewportCoordinator(queue::add,owner::review,()->{},failure::set,NativeBridge::collectPaged);
            request(vc,doc,0,activation.scene(),0);equal(blank,pump(vc,queue,1),"empty activation");
            samples(3,22);equal(liveOne,pump(vc,queue,1),"live ink exact");NativeBridge.cancel(3);equal(blank,pump(vc,queue,1),"cancel visible prefix");check(NativeBridge.revision()==0&&owner.drain()==0,"cancel no edit");samples(3,22);equal(liveOne,pump(vc,queue,1),"live ink after cancel");check(NativeBridge.end(3),"paged end");equal(one,pump(vc,queue,1),"append visible before save");check(NativeBridge.revision()==1,"visible revision");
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
