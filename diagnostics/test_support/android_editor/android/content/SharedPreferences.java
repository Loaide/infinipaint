package android.content;
public final class SharedPreferences {
    private boolean initialized;
    public boolean getBoolean(String key,boolean fallback){return initialized||fallback;}
    public Editor edit(){return new Editor();}
    public final class Editor {private boolean value;public Editor putBoolean(String key,boolean v){value=v;return this;}public boolean commit(){initialized=value;return true;}}
}
