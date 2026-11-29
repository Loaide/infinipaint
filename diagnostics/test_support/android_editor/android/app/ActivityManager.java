package android.app;
public final class ActivityManager {
    public static final class MemoryInfo { public long totalMem; }
    public void getMemoryInfo(MemoryInfo m){m.totalMem=8L<<30;}
}
