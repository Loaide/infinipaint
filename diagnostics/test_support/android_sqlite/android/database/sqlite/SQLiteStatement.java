package android.database.sqlite;
public final class SQLiteStatement implements AutoCloseable {
    final SQLiteDatabase db;long handle;
    SQLiteStatement(SQLiteDatabase db,long handle){this.db=db;this.handle=handle;}
    public void bindLong(int index,long value){SQLiteDatabase.bindLongNative(handle,index,value);}
    public void bindDouble(int index,double value){SQLiteDatabase.bindDoubleNative(handle,index,value);}
    public void bindString(int index,String value){SQLiteDatabase.bindStringNative(handle,index,value);}
    public void bindBlob(int index,byte[] value){SQLiteDatabase.bindBlobNative(handle,index,value);}
    void bind(Object[] args){if(args==null)return;for(int i=0;i<args.length;i++){Object v=args[i];int k=i+1;if(v==null)SQLiteDatabase.bindNullNative(handle,k);else if(v instanceof String x)bindString(k,x);else if(v instanceof byte[] x)bindBlob(k,x);else if(v instanceof Double x)bindDouble(k,x);else if(v instanceof Number x)bindLong(k,x.longValue());else throw new SQLiteException("unsupported bind");}}
    public long executeInsert(){int n=executeUpdateDelete();return n==0?-1:db.lastId();}
    public int executeUpdateDelete(){if(SQLiteDatabase.stepNative(handle)!=101)throw new SQLiteException("unexpected SQL row");int n=db.changes();SQLiteDatabase.resetNative(handle);return n;}
    @Override public void close(){if(handle!=0){SQLiteDatabase.finalizeNative(handle);handle=0;}}
}
