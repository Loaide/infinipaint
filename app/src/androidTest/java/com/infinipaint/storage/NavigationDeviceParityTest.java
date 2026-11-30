package com.infinipaint.storage;

import android.content.Context;
import android.opengl.EGL14;
import android.opengl.EGLConfig;
import android.opengl.EGLContext;
import android.opengl.EGLDisplay;
import android.opengl.EGLSurface;
import android.opengl.GLES20;
import android.util.Log;
import androidx.test.platform.app.InstrumentationRegistry;
import com.infinipaint.demo.NativeBridge;
import org.junit.Assume;
import org.junit.Test;
import java.nio.ByteBuffer;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayDeque;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashMap;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicReference;
import static org.junit.Assert.*;

/** Actual device GLES readback, not display presentation. Explicitly opt in;
 * only a newly created private scratch database is written or removed. Run
 * with the isolated app stopped, never concurrently with its activity. */
public final class NavigationDeviceParityTest {
    private static final int W=128,H=64,FRAMES=120;
    private static final long SLICE=384L<<20;
    private long camera;
    private boolean diagnostic;
    private int differingComparisons;
    private void compare(String label, byte[] expected, byte[] actual) {
        if(!diagnostic){assertArrayEquals(label,expected,actual);return;}
        assertEquals(label+" readback length",expected.length,actual.length);
        int[] histogram=new int[256], channels=new int[4];
        int pixels=0, values=0, max=0, first=-1;
        int minX=W,minY=H,maxX=-1,maxY=-1;
        long absolute=0;
        for(int i=0;i<expected.length;i+=4){
            boolean changed=false;
            for(int c=0;c<4;c++){
                int d=Math.abs((expected[i+c]&255)-(actual[i+c]&255));
                histogram[d]++; absolute+=d; max=Math.max(max,d);
                if(d!=0){changed=true;values++;channels[c]++;if(first<0)first=i+c;}
            }
            if(changed){pixels++;int x=(i/4)%W,y=(i/4)/W;
                minX=Math.min(minX,x);maxX=Math.max(maxX,x);minY=Math.min(minY,y);maxY=Math.max(maxY,y);}
        }
        StringBuilder nonzero=new StringBuilder();
        for(int d=1;d<histogram.length;d++)if(histogram[d]!=0)nonzero.append(d).append(':').append(histogram[d]).append(' ');
        if(values!=0)differingComparisons++;
        Log.i("IP_NAV_PARITY",label+" pixels="+pixels+"/"+(W*H)+" values="+values+"/"+expected.length+
            " max="+max+" sumAbs="+absolute+" RGBAcounts="+Arrays.toString(channels)+
            " histogram="+nonzero+" bounds="+minX+","+minY+".."+maxX+","+maxY+
            (first<0?"":" first="+first+" expected="+(expected[first]&255)+" actual="+(actual[first]&255)));
    }
    private static final class Surface implements AutoCloseable {
        EGLDisplay display=EGL14.EGL_NO_DISPLAY;
        EGLContext context=EGL14.EGL_NO_CONTEXT;
        EGLSurface surface=EGL14.EGL_NO_SURFACE;
        void open(){
            display=EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY);
            assertTrue(display!=EGL14.EGL_NO_DISPLAY);
            int[] version=new int[2];assertTrue(EGL14.eglInitialize(display,version,0,version,1));
            assertTrue(EGL14.eglBindAPI(EGL14.EGL_OPENGL_ES_API));
            int[] attrs={EGL14.EGL_SURFACE_TYPE,EGL14.EGL_PBUFFER_BIT,EGL14.EGL_RENDERABLE_TYPE,EGL14.EGL_OPENGL_ES2_BIT,
                EGL14.EGL_RED_SIZE,8,EGL14.EGL_GREEN_SIZE,8,EGL14.EGL_BLUE_SIZE,8,EGL14.EGL_ALPHA_SIZE,8,
                EGL14.EGL_SAMPLE_BUFFERS,0,EGL14.EGL_NONE};
            EGLConfig[] configs=new EGLConfig[1];int[] count=new int[1];
            assertTrue(EGL14.eglChooseConfig(display,attrs,0,configs,0,1,count,0));assertTrue(count[0]>0);
            surface=EGL14.eglCreatePbufferSurface(display,configs[0],new int[]{EGL14.EGL_WIDTH,W,EGL14.EGL_HEIGHT,H,EGL14.EGL_NONE},0);
            context=EGL14.eglCreateContext(display,configs[0],EGL14.EGL_NO_CONTEXT,new int[]{EGL14.EGL_CONTEXT_CLIENT_VERSION,2,EGL14.EGL_NONE},0);
            assertTrue(surface!=EGL14.EGL_NO_SURFACE&&context!=EGL14.EGL_NO_CONTEXT);
            assertTrue(EGL14.eglMakeCurrent(display,surface,surface,context));
            Log.i("IP_NAV_PARITY",GLES20.glGetString(GLES20.GL_RENDERER)+" | "+GLES20.glGetString(GLES20.GL_VERSION));
            NativeBridge.contextCreated();NativeBridge.resizeViewport(W,H);NativeBridge.suspend(true);
        }
        @Override public void close(){if(display==EGL14.EGL_NO_DISPLAY)return;
            EGL14.eglMakeCurrent(display,EGL14.EGL_NO_SURFACE,EGL14.EGL_NO_SURFACE,EGL14.EGL_NO_CONTEXT);
            if(context!=EGL14.EGL_NO_CONTEXT)EGL14.eglDestroyContext(display,context);
            if(surface!=EGL14.EGL_NO_SURFACE)EGL14.eglDestroySurface(display,surface);
            EGL14.eglTerminate(display);
        }
    }
    private static byte[] render(){
        NativeBridge.render(2);ByteBuffer b=ByteBuffer.allocateDirect(W*H*4);
        GLES20.glReadPixels(0,0,W,H,GLES20.GL_RGBA,GLES20.GL_UNSIGNED_BYTE,b);
        assertEquals("GLES readback",GLES20.GL_NO_ERROR,GLES20.glGetError());
        byte[] out=new byte[W*H*4];b.position(0);b.get(out);return out;
    }
    private static void drain(ArrayDeque<Runnable> q){int n=0;while(!q.isEmpty()){q.removeFirst().run();assertTrue("bounded callback queue",++n<2000);}}
    private static byte[] frame(ViewportCoordinator vc,ArrayDeque<Runnable> q,AtomicReference<Throwable> error,boolean cold){
        for(int i=0;i<(cold?2000:1);++i){
            drain(q);vc.frameStarted();byte[] bytes=render();int flags=NativeBridge.pagedFrameFlags();
            if((flags&512)!=0)vc.released();assertNull("viewport failure",error.get());
            assertNotEquals("frame failed",4,flags&255);
            if((flags&255)==1){drain(q);return bytes;}
        }
        throw new AssertionError("Current target not presented; flags="+NativeBridge.pagedFrameFlags());
    }
    private void request(ViewportCoordinator vc,UUID doc,long scene,int i){
        double[] m=NavigationScenario.mapping(i);NativeBridge.setCamera(m[0],m[1],m[2]);
        vc.request(new ViewportCoordinator.Intent(doc,NativeBridge.revision(),scene,++camera,NativeBridge.pagedContextGeneration(),m[0],m[1],m[2],W,H));
    }
    private void scenario(Path scratch,boolean pen)throws Exception{
        final String label=pen?"pen":"dense";
        if(diagnostic)Log.i("IP_NAV_PARITY","BEGIN "+label);
        try(Surface gl=new Surface()){
            gl.open();try(DocumentDatabase db=DocumentDatabase.open(scratch.resolve("canonical.sqlite").toFile(),true)){
                UUID doc=NavigationScenario.fixture(db,pen);
                EditorStore.activate(db,doc,SLICE,db.view(doc));
                Map<Integer,byte[]> oracle=new HashMap<>();
                for(int i:new int[]{0,17,58,120}){double[] m=NavigationScenario.mapping(i);NativeBridge.setCamera(m[0],m[1],m[2]);oracle.put(i,render());if(diagnostic)compare(label+" reference repeat "+i,oracle.get(i),render());}
                assertFalse("moving ink witness",Arrays.equals(oracle.get(0),oracle.get(17)));
                PagedSession owner=new PagedSession(db,scratch.resolve("derived").toFile(),SLICE);
                ArrayDeque<Runnable> q=new ArrayDeque<>();AtomicReference<Throwable> error=new AtomicReference<>();
                ViewportCoordinator vc=new ViewportCoordinator(q::add,owner::review,()->{},error::set,NativeBridge::collectPaged,true);
                try{
                    long scene=owner.activate(doc,db.view(doc)).scene();request(vc,doc,scene,0);
                    compare(label+" cold same-camera v1 RGBA",oracle.get(0),frame(vc,q,error,true));
                    if(diagnostic)Log.i("IP_NAV_PARITY",label+" cold metrics="+Arrays.toString(NativeBridge.pagedMetrics()));
                    long[] before=NativeBridge.pagedMetrics();long packets=owner.review().counters()[8];
                    for(int i=1;i<=FRAMES;++i){request(vc,doc,scene,i);byte[] actual=frame(vc,q,error,false);
                        if(oracle.containsKey(i))compare(label+" warm same-camera v1 RGBA "+i,oracle.get(i),actual);}
                    long[] after=NativeBridge.pagedMetrics();
                    if(diagnostic)Log.i("IP_NAV_PARITY",label+" warm before="+Arrays.toString(before)+" after="+Arrays.toString(after)+" packetReadsBefore="+packets+" after="+owner.review().counters()[8]);
                    assertEquals("base upload bytes",before[20],after[20]);assertEquals("canonical packets",packets,owner.review().counters()[8]);
                    assertEquals("ordered completions",before[14],after[14]);assertEquals("ordered aborts",before[15],after[15]);
                    assertEquals("upload violations",before[17],after[17]);assertTrue(after[1]<=16L<<20&&after[10]<=16L<<20);
                    if(!pen)assertEquals("compact fast path required, not exact slow fallback",FRAMES,after[21]-before[21]);
                    Log.i("IP_NAV_PARITY",(diagnostic?"DIAGNOSTIC structural checks passed; see pixel comparison results: ":"PASS ")+(pen?"looped pen":"40032 fixture")+" 120 current, no base uploads/reads/ordered restarts; metrics="+Arrays.toString(after));
                }finally{vc.cancel();drain(q);NativeBridge.suspend(true);owner.close();}
            }
        }
    }
    @Test public void actualGlesParity()throws Exception{
        Assume.assumeTrue("Explicit -e ipNavigationParity true required","true".equals(InstrumentationRegistry.getArguments().getString("ipNavigationParity")));
        diagnostic="true".equals(InstrumentationRegistry.getArguments().getString("ipNavigationDiagnostic"));
        differingComparisons=0;
        Context ctx=InstrumentationRegistry.getInstrumentation().getTargetContext();assertEquals("com.infinipaint.demo.stageb.m03verify",ctx.getPackageName());
        Path scratch=Files.createTempDirectory(ctx.getCacheDir().toPath(),"ip-navigation-parity-");
        try{
            if(!diagnostic){scenario(Files.createDirectory(scratch.resolve("pen")),true);scenario(Files.createDirectory(scratch.resolve("dense")),false);}
            else {
                // Collect both scenes in a single device run even if one fails.
                // Never convert a failed pixel or structural check into acceptance.
                Throwable failure=null;
                for(boolean pen:new boolean[]{true,false}){
                    try{scenario(Files.createDirectory(scratch.resolve(pen?"pen":"dense")),pen);}
                    catch(AssertionError|Exception e){Log.e("IP_NAV_PARITY","Diagnostic scenario failed: "+(pen?"pen":"dense"),e);if(failure==null)failure=e;}
                }
                Log.i("IP_NAV_PARITY","DIAGNOSTIC differingComparisons="+differingComparisons);
                if(failure!=null)throw new AssertionError("Structural diagnostic failure; see IP_NAV_PARITY",failure);
                assertEquals("Exact parity comparisons failed; see IP_NAV_PARITY",0,differingComparisons);
            }
        }
        finally{try(var paths=Files.walk(scratch)){for(Path p:paths.sorted(Comparator.reverseOrder()).collect(java.util.stream.Collectors.toList()))Files.deleteIfExists(p);}}
    }
}
