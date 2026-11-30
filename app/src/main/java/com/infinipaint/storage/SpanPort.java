package com.infinipaint.storage;

/** Worker-confined derived catalog port for the opt-in paged EditorStore and diagnostics.
 * Source methods are called synchronously inside the caller's SQLite transaction.
 * No Java object is retained by native code after a call. */
final class SpanPort {
    static {System.loadLibrary("ip_tablet");}
    private SpanPort() {}
    // Distinguish a bounded-work refusal from corruption, cancellation and I/O.
    static final class CapacityException extends IllegalStateException {
        private static final long serialVersionUID=1L;
        CapacityException(String message){super(message);}
    }
    interface Source {
        void rewind();
        byte[] nextMetadata();
        byte[] selectMetadata(long id);
        byte[] chunk(int ordinal);
        boolean cancelled();
    }
    static native long prepare(String directory,long hi,long lo,long revision,long ceiling,
                               long head,long tail,long count,Source source);
    static native long prepareReopen(String directory,long hi,long lo,long revision,long ceiling,long head,long tail,long count,Source source);
    private static native byte[] nextVectorPlan(long token,long cursor,Source source);
    private static native byte[] readVectorPage(long token,long cursor,byte[] plan,Source source);
    interface VectorVisitor {
        byte[] select(byte[] plan);
        void accept(byte[] plan,byte[] data);
    }
    // Private staging only until EOF and successful SQL endTransaction.
    static void visitVectors(long token,long hi,long lo,long revision,double x0,double y0,double x1,double y1,Source source,VectorVisitor visitor){
        long cursor=beginOrderedViewport(token,hi,lo,revision,x0,y0,x1,y1);
        if(cursor<=0)throw new IllegalStateException("Invalid vector cursor");
        try{
            while(true){
                if(source.cancelled())throw new IllegalStateException("Obsolete vector stream");
                byte[] plan=nextVectorPlan(token,cursor,source);if(plan==null)break;
                byte[] selected=visitor.select(plan.clone());validateSelection(plan,selected);
                byte[] data=selected==null?null:readVectorPage(token,cursor,selected,source);
                visitor.accept(plan,data);
            }
            if(source.cancelled())throw new IllegalStateException("Obsolete vector stream");
        }finally{endViewport(token,cursor);}
    }
    private static void validateSelection(byte[] plan,byte[] selected){
        if(selected==null)return;
        var p=java.nio.ByteBuffer.wrap(plan).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        var s=java.nio.ByteBuffer.wrap(selected).order(java.nio.ByteOrder.LITTLE_ENDIAN);
        if(selected.length<40||s.getInt(0)!=0x4c505649||s.getInt(4)!=1||!java.util.Arrays.equals(plan,16,40,selected,16,40))throw new IllegalArgumentException("Foreign vector selection");
        int n=s.getInt(8),packets=0,at=0;
        if(n<=0||n>p.getInt(8)||selected.length!=40+160*n)throw new IllegalArgumentException("Invalid vector selection extent");
        for(int i=0;i<n;i++){
            int first=40+i*160;
            while(at<p.getInt(8)&&!java.util.Arrays.equals(plan,40+at*160,200+at*160,selected,first,first+160))at++;
            if(at==p.getInt(8))throw new IllegalArgumentException("Vector selection not an ordered subset");
            at++;packets+=s.getInt(first+28);
        }
        if(packets!=s.getInt(12))throw new IllegalArgumentException("Invalid vector selection count");
    }
    static native byte[] query(long token,long hi,long lo,long revision,double minX,double minY,
                               double maxX,double maxY,int groupLimit,int packetLimit,Source source);
    // Independent bounded descriptor plan and selected verified packet reads.
    static native byte[] vectorPlan(long token,long hi,long lo,long revision,double minX,double minY,double maxX,double maxY,int groups,Source source);
    static native byte[] vectorRead(long token,long hi,long lo,long revision,byte[] plan,Source source);
    private static native long[] beginViewport(long token,long hi,long lo,long revision,double minX,double minY,
                                               double maxX,double maxY,int groups,int packets,Source source);
    private static native byte[] nextViewport(long token,long cursor,Source source);
    private static native void endViewport(long token,long cursor);
    // One source snapshot, one query, and one bounded result. Never publish a
    // prefix, even if cancellation or a late callback fails after several pages.
    // Source MUST remain the same pinned transaction for the entire call;
    // native retains one verified record lease between pages, not a Java ref.
    static final int COMPLETE_PACKETS=(8*1024*1024)/(6*9*Float.BYTES);
    static byte[] completeViewport(long token,long hi,long lo,long revision,double minX,double minY,
                                   double maxX,double maxY,Source source) {
        return completeViewport(token,hi,lo,revision,minX,minY,maxX,maxY,source,COMPLETE_PACKETS,COMPLETE_PACKETS);
    }
    static byte[] completeViewport(long token,long hi,long lo,long revision,double minX,double minY,
                                   double maxX,double maxY,Source source,int groupCredit,int packetCredit) {
        if(groupCredit<=0||groupCredit>COMPLETE_PACKETS||packetCredit<=0||packetCredit>COMPLETE_PACKETS)throw new IllegalArgumentException("Invalid viewport credit");
        long[] plan=beginViewport(token,hi,lo,revision,minX,minY,maxX,maxY,groupCredit,packetCredit,source);
        if(plan==null||plan.length!=3||plan[0]<=0)throw new IllegalStateException("Invalid viewport plan");
        long cursor=plan[0];
        try {
            final int header=24,group=160,packet=172,magic=0x31565049;
            if(plan[1]<0||plan[1]>COMPLETE_PACKETS||plan[2]<plan[1]||plan[2]>COMPLETE_PACKETS)
                throw new IllegalStateException("Invalid viewport totals");
            int groups=(int)plan[1],packets=(int)plan[2];
            // Optional prefetch must not decode an expensive dense margin.
            if(groups>groupCredit||packets>packetCredit)throw new CapacityException("Span capacity exceeded");
            byte[] result=new byte[header+groups*group+packets*packet];
            java.nio.ByteBuffer.wrap(result).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                    .putInt(magic).putInt(2).putInt(groups).putInt(packets).putLong(revision);
            int at=header,seenGroups=0,seenPackets=0;
            while(true) {
                if(source.cancelled())throw new IllegalStateException("Obsolete viewport request");
                byte[] page=nextViewport(token,cursor,source);
                if(page==null)break;
                if(page.length<header)throw new IllegalStateException("Invalid viewport page");
                var b=java.nio.ByteBuffer.wrap(page).order(java.nio.ByteOrder.LITTLE_ENDIAN);
                if(b.getInt()!=magic||b.getInt()!=1)throw new IllegalStateException("Invalid viewport page version");
                int g=b.getInt(),p=b.getInt();
                if(g<=0||g>128||p<g||p>512||g>groups-seenGroups||p>packets-seenPackets||
                        b.getLong()!=revision||page.length!=header+g*group+p*packet||page.length-header>result.length-at)
                    throw new IllegalStateException("Invalid viewport page extent");
                System.arraycopy(page,header,result,at,page.length-header);
                at+=page.length-header;seenGroups+=g;seenPackets+=p;
            }
            if(at!=result.length||seenGroups!=groups||seenPackets!=packets||source.cancelled())
                throw new IllegalStateException("Incomplete or obsolete viewport");
            return result;
        } finally {endViewport(token,cursor);}
    }
    // Diagnostic bounded range stream. All pages belong to a single pinned
    // canonical source transaction. The consumer must keep output private
    // until EOF AND successful endTransaction; it must discard on any error.
    private static native long beginOrderedViewport(long token,long hi,long lo,long revision,
                                                      double minX,double minY,double maxX,double maxY);
    static long visitOrdered(long token,long hi,long lo,long revision,double minX,double minY,double maxX,double maxY,
                             Source source,java.util.function.Consumer<byte[]> consume) {
        long cursor=beginOrderedViewport(token,hi,lo,revision,minX,minY,maxX,maxY);
        if(cursor<=0)throw new IllegalStateException("Invalid ordered cursor");
        try {
            long pages=0;
            while(true){
                if(source.cancelled())throw new IllegalStateException("Obsolete ordered viewport");
                byte[] page=nextViewport(token,cursor,source);
                if(page==null)break;
                consume.accept(page);pages=Math.incrementExact(pages);
            }
            if(source.cancelled())throw new IllegalStateException("Obsolete ordered viewport");
            return pages;
        }finally{endViewport(token,cursor);}
    }
    // Review-only edit transaction. Caller must capture all touched links
    // before mutation, then publish only after canonical SQL durability.
    static native void startEdit(long token);
    static native void captureEdit(long token,long id,boolean geometry,Source source);
    static native void publishEdit(long token,long hi,long lo,long revision,long ceiling,long head,long tail,long count,Source source);
    static native void abortEdit(long token);
    static native void invalidate(long token);
    static native long[] counters(long token);
    static native void close(long token);
    // Single application-wide viewport exchange. Intent update/cancel are
    // lightweight; available/collect/stage are storage-worker operations.
    static final int READY=0,OBSOLETE=1,BUSY=2,INVALID=3,MORE=4;
    static native long exchangeRequest(long hi,long lo,long revision,long scene,long camera,long context,
                                       double x,double y,double zoom,int width,int height);
    static native boolean exchangeReuse(long hi,long lo,long revision,long scene,long camera,long context,
                                         double x,double y,double zoom,int width,int height);
    // Covered hits need neither a new storage ticket nor a worker callback
    // unless an incompatible outstanding ticket has just been invalidated.
    static final int UNCOVERED=0,COVERED=1,COVERED_RETIRED=2;
    static native int exchangeAdoptCovered(long hi,long lo,long revision,long scene,long camera,long context,
                                           double x,double y,double zoom,int width,int height);
    static native void exchangeCancel();
    static native void exchangeCollect();
    static native int exchangeAvailable(long serial);
    // Native wire lease: prepare under a pinned SQLite read transaction,
    // finish only after successful endTransaction, discard on every exit.
    static native int prepareStage(long token,long serial,long hi,long lo,long revision,long scene,long camera,long context,
                                   double minX,double minY,double maxX,double maxY,int groupCredit,int packetCredit,Source source);
    // The production path uses native byte-derived admission; diagnostics
    // keep their explicit legacy expanded group/packet credits.
    static native int prepareDemandStage(long token,long serial,long hi,long lo,long revision,long scene,long camera,long context,
                                         boolean prefetch,Source source);
    static native int prepareOrderedStage(long token,long serial,long hi,long lo,long revision,long scene,long camera,long context,Source source);
    static native int finishStage(long token,long serial);
    static native void discardStage(long token,long serial);
    static native int exchangeStage(long serial,long hi,long lo,long revision,long scene,long camera,long context,
                                    double minX,double minY,double maxX,double maxY,byte[] bytes);

}
