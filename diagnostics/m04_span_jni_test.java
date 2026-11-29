package com.infinipaint.storage;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.*;
import java.util.concurrent.atomic.AtomicReference;

/** Real native catalog + direct packet seek through JNI. Source is an in-memory
 * host fixture, not Android SQLite. Oracle uses the older canonical JNI range. */
final class SpanJniHostTest {
    static final int CHUNK=65520, HEADER=24, GROUP=160, PACKET=172;
    static final long HI=19, LO=37, REV=3;
    static void check(boolean ok,String message){if(!ok)throw new AssertionError(message);}
    static void rejects(Runnable fn){try{fn.run();}catch(IllegalStateException expected){return;}throw new AssertionError("expected rejection");}
    static byte[] digest(byte[] h,byte[] b){try{var d=MessageDigest.getInstance("SHA-256");d.update(h);return d.digest(b);}catch(Exception e){throw new AssertionError(e);}}
    static ByteBuffer le(byte[] b){return ByteBuffer.wrap(b).order(ByteOrder.LITTLE_ENDIAN);}
    static byte[] header(){return ByteBuffer.allocate(80).order(ByteOrder.LITTLE_ENDIAN).putInt(1).putInt(1).putInt(1).putInt(1).putInt(2).putFloat(1.9f).putDouble(1).putDouble(.007).putDouble(1).putFloat(.2f).putFloat(.3f).putFloat(.8f).putFloat(.5f).putDouble(4.25).putDouble(-8.5).array();}
    static byte[] samples(int n){ByteBuffer b=ByteBuffer.allocate(n*36).order(ByteOrder.LITTLE_ENDIAN);for(int i=0;i<n;i++)b.putDouble(i/7.).putDouble((i%57)*.25).putDouble(1+i/5*.001).putFloat((i%101)/100f).putFloat(0).putFloat(0);return b.array();}
    static final class Row {
        final long id,prev,next;final byte[] raw,metadata,header;
        Row(long id,long prev,long next,int samples,double offset){this(id,prev,next,samples,offset,false);}
        Row(long id,long prev,long next,int samples,double offset,boolean zigzag){this.id=id;this.prev=prev;this.next=next;
            header=header();if(id==2)le(header).putFloat(48,.9f).putFloat(52,.2f).putFloat(56,.1f);raw=samples(samples);
            ByteBuffer p=le(raw);for(int i=0;i<samples;i++)p.putDouble(i*36,(samples>1000?i:p.getDouble(i*36))+offset);
            if(zigzag)for(int i=0;i<samples;i++){p.putDouble(i*36,offset+i*100);p.putDouble(i*36+8,(i%2)*1000.);p.putDouble(i*36+16,1+i*.1);}
            metadata=ByteBuffer.allocate(156).order(ByteOrder.LITTLE_ENDIAN).putLong(id).putLong(prev).putLong(next).putLong(REV).putLong(REV).putInt(samples).put(header).put(digest(header,raw)).array();}
        Row(Row from,long prev,long next,long content,long geometry){this.id=from.id;this.prev=prev;this.next=next;
            raw=from.raw.clone();header=from.header.clone();metadata=from.metadata.clone();le(metadata).putLong(8,prev).putLong(16,next).putLong(24,content).putLong(32,geometry);}
    }
    static final class Source implements SpanPort.Source {
        final List<Row> rows;final Map<Long,Row> byId=new HashMap<>();int cursor,polls,stopAt=Integer.MAX_VALUE,selects,chunks,rewinds,failSelectAt=Integer.MAX_VALUE,cancelSelectAt=Integer.MAX_VALUE;Row current;boolean corrupt,extra,shortChunk,wrongId,throwRead;Runnable pollHook;
        Source(List<Row> rows){this.rows=rows;for(Row r:rows)byId.put(r.id,r);}
        public void rewind(){cursor=0;current=null;rewinds++;}
        public boolean cancelled(){if(pollHook!=null)pollHook.run();return ++polls>=stopAt||selects>=cancelSelectAt;}
        public byte[] nextMetadata(){if(cursor==rows.size())return null;current=rows.get(cursor++);return current.metadata.clone();}
        public byte[] selectMetadata(long id){selects++;if(selects>=failSelectAt)throw new IllegalArgumentException("late select failure");current=byId.get(id);if(current==null)return null;byte[] b=current.metadata.clone();if(wrongId)le(b).putLong(0,id+1);return b;}
        public byte[] chunk(int ordinal){chunks++;if(throwRead)throw new IllegalArgumentException("test source failure");int start=ordinal*CHUNK;
            if(start>=current.raw.length)return extra?new byte[36]:null;
            byte[] b=Arrays.copyOfRange(current.raw,start,Math.min(current.raw.length,start+CHUNK));
            if(corrupt&&start+b.length==current.raw.length)b[b.length-4]^=1;
            if(shortChunk&&ordinal==0)b=Arrays.copyOf(b,b.length-36);return b;}
        void reset(){polls=0;stopAt=failSelectAt=cancelSelectAt=Integer.MAX_VALUE;pollHook=null;corrupt=extra=shortChunk=wrongId=throwRead=false;}
    }
    static long prepare(Path dir,Source src){return SpanPort.prepare(dir.toString(),HI,LO,REV,100,src.rows.get(0).id,src.rows.get(src.rows.size()-1).id,src.rows.size(),src);}
    static byte[] query(long t,Source src,double left,double right,int groups,int packets){return SpanPort.query(t,HI,LO,REV,left,-100,right,100,groups,packets,src);}
    static byte[] oracle(Row row,int first,int count){long t=StorePort.rangeBegin(row.header,row.raw.length/36,first,count);try{for(int p=0;p<row.raw.length;p+=64*36)StorePort.rangeChunk(t,row.raw,p,Math.min(64*36,row.raw.length-p));return StorePort.rangeFinish(t);}finally{StorePort.rangeDiscard(t);}}
    static int compare(byte[] b,Source s,List<Long> expectedIds){return compareAt(b,s,expectedIds,REV);}
    static int compareAt(byte[] b,Source s,List<Long> expectedIds,long revision){ByteBuffer p=le(b);check(p.getInt()==0x31565049,"batch magic");int version=p.getInt();check(version==1||version==2,"batch version");int groups=p.getInt(),packets=p.getInt();check(p.getLong()==revision&&b.length==HEADER+groups*GROUP+packets*PACKET,"batch size");
        List<Long> order=new ArrayList<>();int seen=0,lastEnd=0;long last=0;
        for(int g=0;g<groups;g++){long id=p.getLong(),content=p.getLong(),geom=p.getLong();int first=p.getInt(),count=p.getInt();check(content==le(s.byId.get(id).metadata).getLong(24)&&geom==le(s.byId.get(id).metadata).getLong(32)&&count>0&&count<=64,"group identity");
            if(id!=last){order.add(id);lastEnd=0;last=id;}check(first>=lastEnd,"span ordinal order");lastEnd=first+count;
            float x0=p.getFloat(),y0=p.getFloat(),x1=p.getFloat(),y1=p.getFloat();check(x0<=x1&&y0<=y1,"conservative box");byte[] h=new byte[80],digest=new byte[32];p.get(h);p.get(digest);Row row=s.byId.get(id);check(row!=null&&Arrays.equals(h,row.header)&&Arrays.equals(digest,digest(h,row.raw)),"canonical identity");
            byte[] expected=oracle(row,first,count);check(le(expected).getInt(16)==count,"oracle count");
            for(int i=0;i<count;i++){int at=p.position();int ref=108+i*164;
                // First 132 bytes are exact coefficients/pressure/chord fields;
                // the new conservative bounds intentionally include larger v1 pads.
                check(Arrays.equals(b,at,at+132,expected,ref,ref+132),"exact legacy coefficients");
                check(p.getInt(at+4)==first+i,"exact ordinal");
                check(x0<=p.getDouble(at+132)&&y0<=p.getDouble(at+140)&&x1>=p.getDouble(at+148)&&y1>=p.getDouble(at+156),"group encloses packet");
                check(p.getInt(at+168)>0&&p.getInt(at+168)%6==0,"v1 vertices");p.position(at+PACKET);seen++;
            }
        }
        check(order.equals(expectedIds)&&seen==packets&&!p.hasRemaining(),"paint order and packet total: "+order);return packets;
    }
    static void exportFrames(Path dir,long token,Source source)throws Exception{
        Files.createDirectories(dir);
        int bytes=16;for(Row r:source.rows)bytes+=92+r.raw.length;
        ByteBuffer canonical=ByteBuffer.allocate(bytes).order(ByteOrder.LITTLE_ENDIAN).putInt(source.rows.size()).putInt(0).putLong(REV);
        for(Row r:source.rows)canonical.putLong(r.id).putInt(r.raw.length/36).put(r.header).put(r.raw);
        Files.write(dir.resolve("canonical.bin"),canonical.array());
        for(int i=0;i<48;i++){
            double x,y,z;
            if(i<24){z=new double[]{.1,.25,.5,1,2,4,8,16}[i%8];x=4.25-(i%3)*4;y=-8.5-(i%4)*2;}
            else if(i==45){z=.1;x=30000;y=-12;}
            else if(i<46){z=new double[]{1,2,4,8,16}[i%5];x=30000+(i-24)*150;y=-12+(i%3)*2;}
            else{z=1;x=100000;y=100000;}
            double fx=(float)x,fy=(float)y,fz=(float)z;
            byte[] packet=SpanPort.completeViewport(token,HI,LO,REV,fx,fy,fx+128/fz,fy+64/fz,source);
            if(i==45)check(le(packet).getInt(12)>512,"multi-page pixel fixture");
            ByteBuffer frame=ByteBuffer.allocate(24+packet.length).order(ByteOrder.LITTLE_ENDIAN).putDouble(x).putDouble(y).putDouble(z).put(packet);
            Files.write(dir.resolve("frame-"+i+".bin"),frame.array());
        }
    }
    static byte[] complete(long t,Source s,double left,double right){return SpanPort.completeViewport(t,HI,LO,REV,left,-100,right,100,s);}
    static void continuation(long t,Source s){
        byte[] small=query(t,s,-100,100,128,512),assembled=complete(t,s,-100,100);le(small).putInt(4,2);
        check(Arrays.equals(small,assembled),"small complete bytes");
        check(compare(complete(t,s,99999,100000),s,List.of())==0,"empty continuation");
        rejects(()->query(t,s,-100,65000,128,512));
        int before=s.selects;long rawBefore=SpanPort.counters(t)[5];byte[] wide=complete(t,s,-100,65000);int pages=s.selects-before;
        int packets=compare(wide,s,List.of(7L,2L,9L,11L));check(packets>512&&pages==4&&SpanPort.counters(t)[5]-rawBefore==4147+5,"real multi-page cross-stroke range");
        check(Arrays.equals(wide,complete(t,s,-100,65000)),"repeat continuation deterministic");
        s.failSelectAt=s.selects+4;try{complete(t,s,-100,65000);throw new AssertionError("late failure lost");}catch(IllegalArgumentException e){check(e.getMessage().equals("late select failure"),"late callback exception");}finally{s.reset();}
        check(Arrays.equals(wide,complete(t,s,-100,65000)),"cursor recovery after late exception");
        s.cancelSelectAt=s.selects+4;rejects(()->complete(t,s,-100,65000));s.reset();
        check(Arrays.equals(wide,complete(t,s,-100,65000)),"cursor recovery after late cancellation");
        rejects(()->SpanPort.completeViewport(t,HI,LO,REV+1,-100,-100,65000,100,s));
        check(Arrays.equals(wide,complete(t,s,-100,65000)),"cursor recovery after stale revision");
        int[] probes={0};
        s.pollHook=()->{if(s.selects>=before+4){rejects(()->query(t,s,-100,100,128,512));rejects(()->SpanPort.close(t));probes[0]++;}};
        try{check(Arrays.equals(wide,complete(t,s,-100,65000)),"exclusive lease during reentrant probes");}finally{s.reset();}
        check(probes[0]>0,"reentrant guard exercised");
        System.out.println("PASS complete viewport: packets="+packets+" groups="+le(wide).getInt(8)+" metadata selections="+pages+" exact oracle; once-per-stroke verification; empty/single, late cancellation and callback fault, stale revision, retry");
    }
    static void capacity(Path dir)throws Exception {
        // Group-boundary and packet-boundary overflow are independent.
        Path many=Files.createDirectory(dir.resolve("many"));List<Row> rows=new ArrayList<>();
        for(int i=1;i<=140;i++)rows.add(new Row(i,i==1?0:i-1,i==140?0:i+1,1,i*.25));
        Source s=new Source(rows);long t=SpanPort.prepare(many.toString(),HI,LO,REV,140,1,140,140,s);
        try {
            rejects(()->query(t,s,-100,100,128,512));byte[] whole=complete(t,s,-100,100);
            List<Long> expected=rows.stream().map(r->r.id).toList();check(compare(whole,s,expected)==140&&le(whole).getInt(8)==140,"group limit continuation");
        } finally {SpanPort.close(t);}
        Path big=Files.createDirectory(dir.resolve("packet-limit"));Source longSource=new Source(List.of(new Row(1,0,0,SpanPort.COMPLETE_PACKETS+1,0)));
        long large=prepare(big,longSource);
        try {
            rejects(()->complete(large,longSource,-100,50000));
            byte[] small=complete(large,longSource,15000,15001);check(compare(small,longSource,List.of(1L))>0,"packet overflow recovery");
            rejects(()->complete(large,longSource,100,0));
            check(Arrays.equals(small,complete(large,longSource,15000,15001)),"invalid window recovery");
        } finally {SpanPort.close(large);}
        Path vertex=Files.createDirectory(dir.resolve("vertex-limit"));Source zig=new Source(List.of(new Row(1,0,0,5000,0,true)));
        long v=prepare(vertex,zig);
        try {
            long prior=SpanPort.counters(v)[3];
            try{SpanPort.completeViewport(v,HI,LO,REV,-100,-100,501000,2000,zig);throw new AssertionError("vertex ceiling was not enforced");}
            catch(IllegalStateException expected){check(expected.getMessage().equals("Span capacity exceeded"),"expected aggregate vertex ceiling, got "+expected);}
            check(SpanPort.counters(v)[3]-prior>8,"overflow occurred after first page");
            check(compare(complete(v,zig,100,101),zig,List.of(1L))>0,"vertex overflow retry");
        }finally{SpanPort.close(v);}
        System.out.println("PASS aggregate 8 MiB vertex ceiling: late-page rejection and targeted recovery");
        System.out.println("PASS continuation limits: 140 one-packet groups, 38,837-packet overflow, invalid window and targeted recovery");
    }
    static long openAt(Path dir,Source s,long rev){return SpanPort.prepare(dir.toString(),HI,LO,rev,100,s.rows.isEmpty()?0:s.rows.get(0).id,s.rows.isEmpty()?0:s.rows.get(s.rows.size()-1).id,s.rows.size(),s);}
    static byte[] viewAt(long t,Source s,long rev){return SpanPort.completeViewport(t,HI,LO,rev,-100,-100,1000,100,s);}
    static void advance(long t,Source s,long rev){SpanPort.publishEdit(t,HI,LO,rev,100,s.rows.isEmpty()?0:s.rows.get(0).id,s.rows.isEmpty()?0:s.rows.get(s.rows.size()-1).id,s.rows.size(),s);}
    static Row link(Row row,long prev,long next){return new Row(row,prev,next,le(row.metadata).getLong(24),le(row.metadata).getLong(32));}
    static void edits(Path dir)throws Exception {
        Path path=Files.createDirectory(dir.resolve("local-edits"));Row a=new Row(7,0,2,17,0),b=new Row(2,7,9,33,20),c=new Row(9,2,0,5,200);
        Source old=new Source(List.of(a,b,c));long t=openAt(path,old,3);byte[] original=viewAt(t,old,3);
        SpanPort.startEdit(t);SpanPort.captureEdit(t,2,true,old);SpanPort.abortEdit(t);check(Arrays.equals(original,viewAt(t,old,3)),"abort old canonical edit");
        SpanPort.startEdit(t);SpanPort.captureEdit(t,9,false,old);SpanPort.captureEdit(t,12,true,old);
        Source appended=new Source(List.of(a,b,link(c,2,12),new Row(new Row(12,9,0,8,300),9,0,4,4)));
        int rewinds=old.rewinds;advance(t,appended,4);check(old.rewinds==rewinds&&appended.rewinds==0&&SpanPort.counters(t)[0]==1,"append without rebuild/walk");
        compareAt(viewAt(t,appended,4),appended,List.of(7L,2L,9L,12L),4);rejects(()->viewAt(t,old,3));SpanPort.close(t);
        long reopened=openAt(path,appended,4);check(SpanPort.counters(reopened)[0]==0,"incremental fingerprint equals full reopen");
        SpanPort.startEdit(reopened);SpanPort.captureEdit(reopened,7,false,appended);SpanPort.captureEdit(reopened,2,true,appended);SpanPort.captureEdit(reopened,9,false,appended);
        Source removed=new Source(List.of(link(a,0,9),link(c,7,12),appended.byId.get(12L)));
        advance(reopened,removed,5);compareAt(viewAt(reopened,removed,5),removed,List.of(7L,9L,12L),5);
        SpanPort.startEdit(reopened);SpanPort.captureEdit(reopened,7,false,removed);SpanPort.captureEdit(reopened,9,true,removed);SpanPort.captureEdit(reopened,12,false,removed);
        Source replaced=new Source(List.of(removed.byId.get(7L),new Row(new Row(9,7,12,19,70),7,12,6,6),removed.byId.get(12L)));
        advance(reopened,replaced,6);compareAt(viewAt(reopened,replaced,6),replaced,List.of(7L,9L,12L),6);check(removed.rewinds==0&&replaced.rewinds==0&&SpanPort.counters(reopened)[0]==0,"remove/replace without full walk");SpanPort.close(reopened);
        long again=openAt(path,replaced,6);check(SpanPort.counters(again)[0]==0,"reopen after two local revisions");
        // Deliberately omit changed neighbor: never publish a locally plausible
        // but incomplete canonical change. Postcommit failure invalidates lease.
        SpanPort.startEdit(again);SpanPort.captureEdit(again,9,true,replaced);
        Source bad=new Source(List.of(link(a,0,12),link(replaced.byId.get(12L),7,0)));
        rejects(()->advance(again,bad,7));rejects(()->viewAt(again,replaced,6));SpanPort.close(again);
        long rebuilt=openAt(path,bad,7);check(SpanPort.counters(rebuilt)[0]==1,"canonical recovery after rejected local publication");compareAt(viewAt(rebuilt,bad,7),bad,List.of(7L,12L),7);SpanPort.close(rebuilt);
        System.out.println("PASS derived edit bridge: append/remove/replace, abort, no full source walk/rebuild, durable reopen fingerprint, missing neighbor rejects and canonical recovery");
    }
    static void cleanup(Path p)throws Exception{try(var walk=Files.walk(p)){for(Path f:walk.sorted(Comparator.reverseOrder()).toList())Files.delete(f);}}
    public static void main(String[] args)throws Exception{
        Path dir=Files.createTempDirectory("ip-span-jni-");try{
            Source s=new Source(List.of(new Row(7,0,2,17,0),new Row(2,7,9,33,20),new Row(9,2,11,4097,30000),new Row(11,9,0,5,60000)));
            long t=prepare(dir,s);check(SpanPort.counters(t)[0]==1&&s.rewinds==2,"cold canonical validation and build");
            byte[] a=query(t,s,-100,100,128,512);int n=compare(a,s,List.of(7L,2L));long[] cold=SpanPort.counters(t);check(cold[1]==2&&cold[3]>0,"cold direct cache builds");
            int selected=s.selects;byte[] warm=query(t,s,-100,100,128,512);long[] warmed=SpanPort.counters(t);check(Arrays.equals(a,warm)&&s.selects==selected+2&&warmed[2]>=2&&warmed[4]==cold[4]&&warmed[5]>cold[5],"warm direct seek no refit, full targeted verification");
            byte[] b=query(t,s,32000,32001,128,512);int longN=compare(b,s,List.of(9L));check(longN>0&&longN<4097,"targeted long stroke");
            byte[] empty=query(t,s,99999,100000,128,512);check(compare(empty,s,List.of())==0,"empty viewport");
            rejects(()->query(t,s,-100,100,1,512));rejects(()->query(t,s,-100,100,128,1));
            rejects(()->SpanPort.query(t,HI+1,LO,REV,-100,-100,100,100,128,512,s));rejects(()->SpanPort.query(t,HI,LO,REV+1,-100,-100,100,100,128,512,s));
            AtomicReference<Throwable> wrong=new AtomicReference<>();Thread thread=new Thread(()->{try{query(t,s,-100,100,128,512);}catch(Throwable e){wrong.set(e);}});thread.start();thread.join();check(wrong.get() instanceof IllegalStateException,"worker owner");
            s.stopAt=s.polls+5;rejects(()->query(t,s,-100,100,128,512));s.reset();check(Arrays.equals(a,query(t,s,-100,100,128,512)),"after cancellation");
            SpanPort.close(t);rejects(()->query(t,s,-100,100,128,512));
            s.reset();long reopened=prepare(dir,s);check(SpanPort.counters(reopened)[0]==0,"durable reopen without repack");check(Arrays.equals(a,query(reopened,s,-100,100,128,512)),"reopen parity");
            s.corrupt=true;rejects(()->query(reopened,s,32000,32001,128,512));s.reset();SpanPort.close(reopened);
            for(int fault=0;fault<4;fault++){s.reset();switch(fault){case 0:s.corrupt=true;break;case 1:s.extra=true;break;case 2:s.shortChunk=true;break;default:s.stopAt=12;break;}rejects(()->prepare(dir,s));}
            s.reset();s.throwRead=true;try{prepare(dir,s);throw new AssertionError("callback exception lost");}catch(IllegalArgumentException e){check(e.getMessage().equals("test source failure"),"callback exception preserved");}
            s.reset();long after=prepare(dir,s);check(Arrays.equals(a,query(after,s,-100,100,128,512)),"after faulty prepares");continuation(after,s);if(args.length>0)exportFrames(Path.of(args[0]),after,s);SpanPort.close(after);capacity(dir);edits(dir);
            System.out.println("PASS JNI catalog: cold/reopen, exact ordered legacy coefficients, bounded warm direct seeking, long targeted stroke, overflow, revision/UUID/thread/stale token, cancellation and corrupt/extra/short chunk, callback exception; packets="+(n+longN)+" warm counters="+Arrays.toString(warmed));
        }finally{cleanup(dir);}
    }
}
