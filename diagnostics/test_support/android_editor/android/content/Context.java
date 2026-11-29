package android.content;
import java.io.File;
public final class Context {
    public static final String ACTIVITY_SERVICE="activity";
    public static final int MODE_PRIVATE=0;
    private final File root;private final SharedPreferences prefs=new SharedPreferences();
    public Context(File root){this.root=root;}
    public Context getApplicationContext(){return this;}
    public File getNoBackupFilesDir(){return root;}
    public SharedPreferences getSharedPreferences(String name,int mode){return prefs;}
    public Object getSystemService(String service){return new android.app.ActivityManager();}
}
