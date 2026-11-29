package android.os;
import java.util.concurrent.*;
public final class Looper {
    private static final Looper MAIN=new Looper(true);
    final ConcurrentLinkedQueue<Runnable> queue=new ConcurrentLinkedQueue<>();
    final ScheduledThreadPoolExecutor worker;
    Looper(boolean main){worker=main?null:new ScheduledThreadPoolExecutor(1,r->{Thread t=new Thread(r,"host-storage-worker");t.setDaemon(true);return t;});}
    public static Looper getMainLooper(){return MAIN;}
    public static void pump(){for(Runnable r;(r=MAIN.queue.poll())!=null;)r.run();}
}
