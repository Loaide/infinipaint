package android.database.sqlite;
public class SQLiteException extends RuntimeException {
    private static final long serialVersionUID=1L;
    public SQLiteException(String message){super(message);}
    public SQLiteException(String message,Throwable cause){super(message,cause);}
}
