package android.database;
/** Host-only subset used by DocumentDatabase, not Android emulation. */
public interface Cursor extends AutoCloseable {
    boolean moveToFirst(); boolean moveToNext(); long getLong(int column);
    double getDouble(int column); String getString(int column); byte[] getBlob(int column);
    @Override void close();
}
