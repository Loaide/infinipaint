package android.util;
public final class Log {
    public static int i(String tag,String text){System.out.println(tag+": "+text);return 0;}
    public static int w(String tag,String text){System.err.println(tag+": "+text);return 0;}
    public static int e(String tag,String text,Throwable e){System.err.println(tag+": "+text);e.printStackTrace();return 0;}
}
