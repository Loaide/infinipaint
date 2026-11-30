package com.infinipaint.storage;
import com.infinipaint.demo.NativeBridge;
import android.os.Looper;
import android.content.Context;
import java.nio.file.*;
import java.util.Arrays;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.BooleanSupplier;
import static com.infinipaint.storage.StageAHostTest.*;

/** Actual EditorStore plus a host Looper and real background storage worker.
 * No Activity, Android lifecycle or Android SQLite runtime simulation claim. */
final class EditorStoreHostTest {
    static EditorStore store;static final AtomicBoolean redraw=new AtomicBoolean();static int frames;
    static void frame(){store.frameStarted();NativeBridge.render(2);store.frameFinished();frames++;}
    static void pump(BooleanSupplier done,String what)throws Exception{
        long deadline=System.nanoTime()+60_000_000_000L; // test timeout, not an acceptance latency target
        while(System.nanoTime()<deadline){Looper.pump();if(redraw.getAndSet(false))frame();if(done.getAsBoolean())return;Thread.sleep(2);}
        throw new AssertionError(what+": "+store.status()+" / "+store.openDiagnostic());
    }
    static void saved(long revision)throws Exception{pump(()->store.acceptsInput()&&store.status().contains("Saved")&&store.status().contains(" "+revision+"/"+revision),"save revision "+revision);}
    static void denseLifecycle()throws Exception{
        Path path=Files.createTempDirectory("ip-editor-dense-");context();NativeBridge.setSmoothingPreset(1);byte[] reference;
        try(DocumentDatabase db=DocumentDatabase.open(path.resolve("documents-v1.sqlite").toFile(),true)){
            // Deliberately exceed compact v3, not merely the legacy v2 cap.
            var doc=StageBHostTest.seedDensePair(db,40961,1,0);EditorStore.activate(db,doc,384L<<20,db.view(doc));reference=render();
        }
        store=EditorStore.get(new Context(path.toFile()));store.viewportSurface(NativeBridge.pagedContextGeneration(),128,64);
        store.attach(new EditorStore.Listener(){public void changed(){}public void redraw(){redraw.set(true);}public void restore(double x,double y,double z){NativeBridge.setCamera(x,y,z);store.camera(x,y,z);redraw();}});
        saved(1);equal(reference,pixels(),"actual EditorStore automatic dense frame");check(NativeBridge.pagedMetrics()[14]>0,"ordered frames committed");
        long committed=NativeBridge.pagedMetrics()[14];
        stroke(82,20);store.save();redraw.set(true);saved(2);check(!Arrays.equals(reference,pixels()),"dense suffix visible");
        pump(()->NativeBridge.pagedMetrics()[18]>0||NativeBridge.pagedMetrics()[14]>committed,"dense suffix decision");check(NativeBridge.pagedMetrics()[18]>0&&NativeBridge.pagedMetrics()[14]==committed,"bounded durable suffix avoids recomposition "+Arrays.toString(NativeBridge.pagedMetrics()));
        long deferred=NativeBridge.pagedMetrics()[18];store.command(1,null,0);saved(3);pump(()->NativeBridge.pagedMetrics()[18]>deferred||NativeBridge.pagedMetrics()[14]>committed,"undo suffix decision");equal(reference,pixels(),"dense suffix undo exact without recomposition");
        check(NativeBridge.pagedMetrics()[14]==committed,"suffix undo did not recompose");
        long[] nav=store.navigationCounters();
        for(int i=1;i<=1000;i++){double x=i==1000?1024:i*.001;NativeBridge.setCamera(x,0,1);store.camera(x,0,1);}
        check(store.navigationCounters()[0]-nav[0]==1000,"dense moves coalesced");
        store.navigationFinished();check(store.navigationCounters()[1]-nav[1]==1,"one settled request");
        redraw.set(true);pump(()->store.acceptsInput(),"dense pan away");byte[] blank=pixels();check(!Arrays.equals(reference,blank)&&NativeBridge.pagedMetrics()[11]==0,"vector retirement");
        NativeBridge.setCamera(0,0,1);store.camera(0,0,1);store.navigationFinished();redraw.set(true);pump(()->store.acceptsInput(),"dense return");equal(reference,pixels(),"actual EditorStore dense return");
        for(int i=0;i<100;i++){Looper.pump();if(redraw.getAndSet(false))frame();Thread.sleep(2);}int settled=frames;
        for(int i=0;i<100;i++){Looper.pump();if(redraw.getAndSet(false))frame();Thread.sleep(2);}check(settled==frames,"dense idle redraw loop");
        glClose();System.out.println("PASS actual EditorStore dense automatic overflow, vector return, exact dense reopen of viewport, no idle redraw callbacks; frames="+frames);
    }
    public static void main(String[] args)throws Exception{
        if(args.length>0&&args[0].equals("dense")){denseLifecycle();return;}
        Path path=Files.createTempDirectory("ip-stagea-editor-");context();NativeBridge.setSmoothingPreset(1);store=EditorStore.get(new Context(path.toFile()));
        store.viewportSurface(NativeBridge.pagedContextGeneration(),128,64);
        store.attach(new EditorStore.Listener(){public void changed(){}public void redraw(){redraw.set(true);}public void restore(double x,double y,double z){NativeBridge.setCamera(x,y,z);store.camera(x,y,z);redraw();}});
        saved(0);byte[] empty=pixels();stroke(1,20);store.save();redraw.set(true);saved(1);byte[] ink=pixels();check(!Arrays.equals(empty,ink),"ink visible after save");
        store.command(1,null,0);saved(2);equal(empty,pixels(),"EditorStore undo");store.command(2,null,0);saved(3);equal(ink,pixels(),"EditorStore redo");
        NativeBridge.setCamera(500,0,1);store.camera(500,0,1);redraw.set(true);pump(()->store.acceptsInput(),"pan away");equal(empty,pixels(),"EditorStore offscreen query");
        NativeBridge.setCamera(0,0,1);store.camera(0,0,1);redraw.set(true);pump(()->store.acceptsInput(),"pan back");equal(ink,pixels(),"EditorStore pan return");
        store.open(true,false);saved(0);equal(empty,pixels(),"EditorStore new doc");store.open(false,true);saved(3);equal(ink,pixels(),"EditorStore switch back");
        // Drain every outstanding main callback and verify no idle redraw loop.
        for(int i=0;i<100;i++){Looper.pump();if(redraw.getAndSet(false))frame();Thread.sleep(2);}int settled=frames;
        for(int i=0;i<100;i++){Looper.pump();if(redraw.getAndSet(false))frame();Thread.sleep(2);}check(settled==frames,"idle redraw loop");
        glClose();System.out.println("PASS actual EditorStore scheduling: paged activation, background SQLite saves, undo/redo, camera, document switching, no idle redraw callbacks; frames="+frames);
    }
}
