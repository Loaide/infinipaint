package android.database.sqlite;
import android.database.Cursor;
import java.io.File;
import java.util.function.Consumer;
/** Host-only direct SQLite binding. No CursorWindow, connection pool or Android runtime behavior. */
public final class SQLiteDatabase implements AutoCloseable {
    static {System.loadLibrary("ip_sqlite_test");}
    public static final int OPEN_READONLY=1,OPEN_READWRITE=2,CREATE_IF_NECESSARY=4,ENABLE_WRITE_AHEAD_LOGGING=8;
    public static final String JOURNAL_MODE_WAL="WAL",SYNC_MODE_FULL="FULL";
    public static final class OpenParams {
        int flags;String journal,sync;
        public static final class Builder {
            private final OpenParams p=new OpenParams();
            public Builder setOpenFlags(int flags){p.flags=flags;return this;}
            public Builder setJournalMode(String journal){p.journal=journal;return this;}
            public Builder setSynchronousMode(String sync){p.sync=sync;return this;}
            public Builder setErrorHandler(Consumer<SQLiteDatabase> ignored){return this;}
            public OpenParams build(){return p;}
        }
    }
    private long handle;private boolean transaction,success;
    private SQLiteDatabase(long handle){this.handle=handle;}
    public static SQLiteDatabase openDatabase(File path,OpenParams p){
        var db=new SQLiteDatabase(openNative(path.getAbsolutePath(),p.flags));
        try{if(p.journal!=null)db.execSQL("PRAGMA journal_mode="+p.journal);if(p.sync!=null)db.execSQL("PRAGMA synchronous="+p.sync);return db;}
        catch(RuntimeException|Error e){db.close();throw e;}
    }
    public void setForeignKeyConstraintsEnabled(boolean value){execSQL("PRAGMA foreign_keys="+(value?1:0));}
    public void beginTransactionNonExclusive(){if(transaction)throw new SQLiteException("nested transaction");execSQL("BEGIN IMMEDIATE");transaction=true;success=false;}
    public boolean inTransaction(){return transaction;}
    public void setTransactionSuccessful(){if(!transaction)throw new SQLiteException("no transaction");success=true;}
    private static final ThreadLocal<Runnable> beforeEnd=new ThreadLocal<>();
    /** Host fault injection only. Run once at the real read transaction boundary. */
    public static void beforeEndForTest(Runnable action){beforeEnd.set(action);}
    public void endTransaction(){if(!transaction)throw new SQLiteException("no transaction");try{
        Runnable action=beforeEnd.get();beforeEnd.remove();
        if(action!=null)try{action.run();}catch(RuntimeException|Error error){execSQL("ROLLBACK");throw error;}
        execSQL(success?"COMMIT":"ROLLBACK");
    }finally{transaction=false;success=false;}}
    public int getVersion(){try(Cursor c=rawQuery("PRAGMA user_version",null)){if(!c.moveToFirst())throw new SQLiteException("no version");return (int)c.getLong(0);}}
    public void setVersion(int value){execSQL("PRAGMA user_version="+value);}
    public SQLiteStatement compileStatement(String sql){return new SQLiteStatement(this,prepareNative(handle,sql));}
    public void execSQL(String sql){execSQL(sql,new Object[0]);}
    public void execSQL(String sql,Object[] args){try(SQLiteStatement s=compileStatement(sql)){s.bind(args);while(stepNative(s.handle)==100){/* PRAGMA returns rows */}}}
    public int delete(String table,String where,String[] args){try(SQLiteStatement s=compileStatement("DELETE FROM "+table+" WHERE "+where)){s.bind(args);return s.executeUpdateDelete();}}
    public Cursor rawQuery(String sql,String[] args){SQLiteStatement s=compileStatement(sql);try{s.bind(args);return new CursorImpl(s);}catch(RuntimeException|Error e){s.close();throw e;}}
    private static final class CursorImpl implements Cursor {
        final SQLiteStatement s;boolean started,done;
        CursorImpl(SQLiteStatement s){this.s=s;}
        public boolean moveToFirst(){if(started)throw new SQLiteException("test cursor already started");return moveToNext();}
        public boolean moveToNext(){started=true;if(done)return false;done=stepNative(s.handle)==101;return !done;}
        public long getLong(int col){return longNative(s.handle,col);}public double getDouble(int col){return doubleNative(s.handle,col);}
        public String getString(int col){return stringNative(s.handle,col);}public byte[] getBlob(int col){return blobNative(s.handle,col);}
        public void close(){s.close();}
    }
    long lastId(){return lastNative(handle);}int changes(){return changesNative(handle);}
    @Override public void close(){if(handle!=0){closeNative(handle);handle=0;}}
    static native long openNative(String path,int flags);static native void closeNative(long db);
    static native long prepareNative(long db,String sql);static native void finalizeNative(long statement);
    static native int stepNative(long statement);static native void resetNative(long statement);
    static native void bindLongNative(long statement,int index,long value);static native void bindDoubleNative(long statement,int index,double value);
    static native void bindStringNative(long statement,int index,String value);static native void bindBlobNative(long statement,int index,byte[] value);static native void bindNullNative(long statement,int index);
    static native long longNative(long statement,int index);static native double doubleNative(long statement,int index);
    static native String stringNative(long statement,int index);static native byte[] blobNative(long statement,int index);
    static native long lastNative(long db);static native int changesNative(long db);
}
