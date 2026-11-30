package com.infinipaint.storage;

import com.infinipaint.demo.NativeBridge;
import java.util.*;
import static com.infinipaint.storage.StageAHostTest.*;
import static com.infinipaint.storage.NavigationScenario.*;
import static com.infinipaint.storage.StageBHostTest.*;

/** Production SQLite -> viewport coordinator -> JNI -> real EGL. Readback time
 * is a synchronized software-driver sample, not SurfaceFlinger presentation. */
final class NavigationHostTest {
    static native long[] calls();
    static final int FRAMES=120;
    static void run(boolean pen)throws Exception{
        try(Fixture f=new Fixture()){
            UUID doc=fixture(f.db,pen);EditorStore.activate(f.db,doc,384L<<20,f.db.view(doc));
            int[] oracleAt={0,17,58,120};Map<Integer,byte[]> oracle=new HashMap<>();
            for(int i:oracleAt){var m=mapping(i);NativeBridge.setCamera(m[0],m[1],m[2]);oracle.put(i,render());}
            check(!Arrays.equals(oracle.get(0),oracle.get(17)),"moving ink oracle");
            f.activate(doc);long cold=System.nanoTime();
            var start=mapping(0);requestAt(f,start);equal(oracle.get(0),pumpOrdered(f,1,2000),"cold exact");long coldMs=ms(cold);
            long[] gl=calls(),before=metrics();long packets=f.owner.review().counters()[8];int reads=f.reads.get();
            long[] times=new long[FRAMES];
            for(int i=1;i<=FRAMES;i++){
                long t=System.nanoTime();requestAt(f,mapping(i));
                while(!f.q.isEmpty())f.q.removeFirst().run();
                f.vc.frameStarted();byte[] actual=render();int flags=NativeBridge.pagedFrameFlags();
                times[i-1]=System.nanoTime()-t;
                check((flags&255)==1,"target was not immediately current at "+i+" flags="+flags);
                if((flags&512)!=0)f.vc.released();
                if(oracle.containsKey(i))equal(oracle.get(i),actual,"warm exact "+i);
            }
            long[] end=calls(),after=metrics();
            check(end[0]==gl[0]&&end[1]==gl[1],"warm allocated/uploaded GPU buffers");
            check(f.reads.get()==reads&&f.owner.review().counters()[8]==packets,"warm canonical reread/rebuild");
            check(after[14]==before[14]&&after[15]==before[15]&&after[17]==before[17]&&f.error.get()==null,"ordered work/credit/error");
            Arrays.sort(times);
            System.out.printf(Locale.ROOT,"PASS %s 120/120 current; cold request-to-readback %d ms; warm readback p50/p95/p99/max %.2f/%.2f/%.2f/%.2f ms; draws/frame %.2f; base uploads=0, buffer allocations=0, canonical reads=0%n",
                pen?"looped pen":"40032 device fixture",coldMs,times[59]/1e6,times[113]/1e6,times[118]/1e6,times[119]/1e6,(end[2]-gl[2])/(double)FRAMES);
        }
    }
    static void requestAt(Fixture f,double[] m){NativeBridge.setCamera(m[0],m[1],m[2]);
        f.vc.request(new ViewportCoordinator.Intent(f.doc,NativeBridge.revision(),f.scene,++camera,NativeBridge.pagedContextGeneration(),m[0],m[1],m[2],128,64));}
    public static void main(String[] args)throws Exception{run(true);run(false);}
}
