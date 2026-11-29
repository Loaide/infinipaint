package android.os;
import java.util.concurrent.TimeUnit;
public final class Handler {
    private final Looper looper;
    public Handler(Looper l){looper=l;}
    public boolean post(Runnable r){if(looper.worker==null)looper.queue.add(r);else looper.worker.execute(r);return true;}
    public boolean postDelayed(Runnable r,long ms){if(looper.worker==null)looper.queue.add(r);else looper.worker.schedule(r,ms,TimeUnit.MILLISECONDS);return true;}
    public void removeCallbacks(Runnable r){looper.queue.removeIf(x->x==r);}
}
