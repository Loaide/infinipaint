package com.infinipaint.storage;

/** Worker-confined paged editing port. Active production pen input commits
 * its sealed Ink directly; append callback remains a host review interface. */
final class PagedPort {
    static {System.loadLibrary("ip_tablet");}
    private PagedPort(){}
    static native long open(long validatedSpanToken,long first,long last);
    static native long[] state(long token);
    static native int append(long token,byte[] header,int samples,DocumentDatabase.ChunkSource source);
    static native int command(long token,long revision,int operation,long[] ids,SpanPort.Source source);
    static native int erase(long token,long spanToken,long revision,double[] path,double tolerance,SpanPort.Source source);
    static native long[] delta(long token);
    static native long[] row(long token,int index);
    static native byte[] header(long token,int index);
    static native byte[] data(long token,int index,int ordinal);
    static native void ack(long token);
    static native void close(long token);
    static native boolean refill(long token,long first,long last);
    static CanonicalSave.Rows rows(long token){return new CanonicalSave.Rows(){
        public long[] row(int i){return PagedPort.row(token,i);}
        public byte[] header(int i){return PagedPort.header(token,i);}
        public byte[] data(int i,int ordinal){return PagedPort.data(token,i,ordinal);}
    };}
}
