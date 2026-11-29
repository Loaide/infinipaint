package com.infinipaint.storage;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.List;
import java.util.ArrayList;
import java.util.Random;
import java.util.UUID;
import android.database.sqlite.SQLiteException;
import android.database.sqlite.SQLiteDatabase;
import static com.infinipaint.storage.SpanJniHostTest.*;
/** The production Java DocumentDatabase/Writer and native span bridge, direct host SQLite. */
final class SpanSqliteHostTest {
    static void insert(DocumentDatabase.Writer w,Row r,long prev){w.insertAfter(r.id,prev,r.header,r.raw.length/36,i->Arrays.copyOfRange(r.raw,i*CHUNK,Math.min(r.raw.length,(i+1)*CHUNK)));}
    static byte[] bytes(DocumentDatabase.SpanBatch batch){ByteBuffer p=batch.packets();check(p.isReadOnly(),"readonly batch");byte[] b=new byte[p.remaining()];p.get(b);return b;}
    static byte[] view(DocumentDatabase.SpanReview review){return bytes(review.completeViewport(1,2,3,-100,-100,1000,100,()->false));}
    static void stale(Runnable action){try{action.run();}catch(SQLiteException expected){return;}throw new AssertionError("expected stale revision");}
    // Compare canonical paint order across read-ahead boundaries and verify
    // malformed source is rejected before an existing derived image changes.
    static void walkPages(Path root)throws Exception {
        Path path=root.resolve("walk.sqlite"),derived=Files.createDirectory(root.resolve("walk-derived"));
        UUID doc;byte[] expected;
        List<Row> rows=new ArrayList<>();List<Long> ids=new ArrayList<>();
        for(long i=1;i<=257;i++)ids.add(i);java.util.Collections.shuffle(ids,new Random(671));
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            doc=db.createDocument();db.reserve(doc,257);
            for(int i=0;i<ids.size();i++){long prev=i==0?0:ids.get(i-1),next=i==256?0:ids.get(i+1);
                rows.add(new Row(new Row(ids.get(i),prev,next,i==128?4097:i==256?129:1+(i%17),i*12),prev,next,1,1));}
            db.commit(doc,0,ids.get(0),ids.get(256),257,w->{long prev=0;for(Row r:rows){insert(w,r,prev);prev=r.id;}});
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                expected=bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false));
                compareAt(expected,new Source(rows),ids,1);
                long[] c=db.spanWalkCounters();check(c[0]==6&&c[1]==514&&c[2]==510&&c[3]==12&&c[4]<=128L*(156+128*36),"cold read-ahead stats "+Arrays.toString(c));
            }
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(r.counters()[0]==0&&Arrays.equals(expected,bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false))),"warm linked walk parity");
            }
            var polls=new java.util.concurrent.atomic.AtomicInteger();try{db.prepareSpanReview(derived.toFile(),doc,()->polls.incrementAndGet()>60);throw new AssertionError("cancel ignored");}
            catch(IllegalStateException ok){check(polls.get()>60,"cancel reached");}
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){check(r.counters()[0]==0,"cancel preserves previous generation");}
        }
        byte[] good=Files.readAllBytes(derived.resolve("pages.bin"));
        long target=ids.get(127),next=ids.get(128);String key=doc.toString();
        var flags=new SQLiteDatabase.OpenParams.Builder().setOpenFlags(SQLiteDatabase.OPEN_READWRITE).build();
        String[] corrupt={"INSERT INTO chunk(doc,id,ordinal,data) SELECT doc,id,1,data FROM chunk WHERE doc=? AND id=? AND ordinal=0", "UPDATE chunk SET data=zeroblob(length(data)) WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET next=0 WHERE doc=? AND id=?", "DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=0"};
        String[] repair={"DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=1", "UPDATE chunk SET data=? WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET next=? WHERE doc=? AND id=?", "INSERT INTO chunk(data,doc,id,ordinal) VALUES(?,?,?,0)"};
        for(int i=0;i<corrupt.length;i++){
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(corrupt[i],new Object[]{key,target});}
            try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),false)){
                try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){throw new AssertionError("corruption accepted "+i+" builds="+r.counters()[0]);}
                catch(RuntimeException ok){check(Arrays.equals(good,Files.readAllBytes(derived.resolve("pages.bin"))),"canonical failure changed derived backing");}
            }
            Object[] args=i==0?new Object[]{key,target}:i==2?new Object[]{next,key,target}:new Object[]{rows.get(127).raw,key,target};
            try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(repair[i],args);}
            try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),false);DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(r.counters()[0]==0&&Arrays.equals(expected,bytes(r.completeViewport(1,2,3,-100,-100,6000,200,()->false))),"repair exact warm parity "+i);
            }
        }
        System.out.println("PASS bounded linked read-ahead: 257 shuffled IDs, page boundaries, inline and long chunk fallback, warm parity, cancellation, extra/missing chunk, wrong digest and broken link rejected before derived mutation");
    }
    static void pointReads(Path root)throws Exception{
        Path path=root.resolve("points.sqlite"),derived=Files.createDirectory(root.resolve("point-derived"));
        var flags=new SQLiteDatabase.OpenParams.Builder().setOpenFlags(SQLiteDatabase.OPEN_READWRITE).build();
        Row a=new Row(1,0,2,1,0),b=new Row(2,1,3,128,10),c=new Row(3,2,0,129,20);
        try(DocumentDatabase db=DocumentDatabase.open(path.toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,3);db.commit(doc,0,1,3,3,w->{insert(w,a,0);insert(w,b,1);insert(w,c,2);});
            String key=doc.toString();
            try(DocumentDatabase.SpanReview r=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                byte[] reference=view(r);long[] stats=db.spanPointCounters();
                check(stats[0]==3&&stats[1]==2&&stats[2]==2&&stats[3]==128*36,"point SQL path "+Arrays.toString(stats));
                String[] bad={"INSERT INTO chunk(doc,id,ordinal,data) SELECT doc,id,1,data FROM chunk WHERE doc=? AND id=? AND ordinal=0", "UPDATE chunk SET data=zeroblob(length(data)) WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET prev=0 WHERE doc=? AND id=?", "DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=0"};
                String[] good={"DELETE FROM chunk WHERE doc=? AND id=? AND ordinal=1", "UPDATE chunk SET data=? WHERE doc=? AND id=? AND ordinal=0", "UPDATE stroke SET prev=? WHERE doc=? AND id=?", "INSERT INTO chunk(data,doc,id,ordinal) VALUES(?,?,?,0)"};
                for(int i=0;i<bad.length;i++){
                    try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(bad[i],new Object[]{key,2L});}
                    try{view(r);throw new AssertionError("point corruption accepted "+i);}catch(RuntimeException expected){}
                    Object[] params=i==0?new Object[]{key,2L}:i==2?new Object[]{1L,key,2L}:new Object[]{b.raw,key,2L};
                    try(SQLiteDatabase sql=SQLiteDatabase.openDatabase(path.toFile(),flags)){sql.execSQL(good[i],params);}
                    check(Arrays.equals(reference,view(r)),"point repair parity "+i);
                }
                System.out.println("PASS bounded point read: inline 1/128 samples, strict 129 fallback, extra/missing chunk, corrupt digest and broken neighbor rejected after activation; exact recovery");
            }
        }
    }
    public static void main(String[] args)throws Exception {
        Path root=Files.createTempDirectory("ip-sqlite-java-");Path derived=Files.createDirectory(root.resolve("derived"));
        try {
            walkPages(root);pointReads(root);
            UUID doc;byte[] last;long finalRevision;
            Row a=new Row(7,0,2,17,0),b=new Row(2,7,9,33,20),c=new Row(9,2,0,5,200);
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),true)){
                doc=db.createDocument();db.reserve(doc,9);db.commit(doc,0,7,9,3,w->{insert(w,a,0);insert(w,b,7);insert(w,c,2);});db.select(doc);
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    byte[] old=view(review);check(le(old).getLong(16)==1&&review.counters()[0]==1,"initial generation");
                    // Rollback after old geometry was captured and canonical row removed.
                    try{db.commit(doc,1,7,9,2,w->{w.remove(2);throw new IllegalArgumentException("rollback test");});throw new AssertionError("rollback not raised");}
                    catch(IllegalArgumentException expected){check(expected.getMessage().equals("rollback test"),"rollback exception");}
                    check(Arrays.equals(old,view(review)),"rollback preserves old derived generation");
                    // ID reservation advances independently of canonical revision.
                    check(db.reserve(doc,10)==10,"reserve after activation");Row d=new Row(12,9,0,8,300);
                    UUID token=UUID.randomUUID();db.commit(doc,token,1,7,12,4,w->insert(w,d,9));
                    check(le(view(review)).getLong(16)==2&&review.counters()[0]==1,"append locally advances generation");
                    db.commit(doc,token,1,7,12,4,w->{throw new AssertionError("idempotent retry wrote again");});
                    check(le(view(review)).getLong(16)==2,"idempotent commit");
                    // Remove then reinsert a record with new geometry; remove a
                    // neighbor in the same transaction before capturing geometry.
                    Row changed=new Row(9,7,12,19,70);
                    db.commit(doc,2,7,12,3,w->{w.remove(2);w.remove(9);insert(w,changed,7);});
                    Source expected=new Source(List.of(new Row(a,0,9,1,1),new Row(changed,7,12,3,3),new Row(d,9,0,2,2)));
                    last=view(review);compareAt(last,expected,List.of(7L,9L,12L),3);check(review.counters()[0]==1,"middle splice no rebuild");
                    // Undo-like same geometry identity with newer content revision.
                    db.commit(doc,3,7,12,3,w->{w.remove(9);insert(w,changed,7);w.restoreGeometryRevision(9,3);});
                    last=view(review);check(le(last).getLong(16)==4&&review.counters()[0]==1,"restored geometry revision");
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(review.counters()[0]==0&&Arrays.equals(last,view(review)),"local durable generation agrees with full canonical proof");
                    db.commit(doc,4,0,0,0,DocumentDatabase.Writer::clear);stale(()->view(review));
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(le(view(review)).getLong(16)==5&&le(view(review)).getInt(8)==0,"clear canonical recovery");
                    long revision=5;var rows=new ArrayList<Row>();var rng=new Random(0x4d04);
                    for(int i=0;i<64;i++){
                        int action=rows.isEmpty()?0:rows.size()>=8?1+rng.nextInt(2):rng.nextInt(3);
                        int at=action==0?rng.nextInt(rows.size()+1):rng.nextInt(rows.size());
                        Row removed=action==0?null:rows.remove(at);long prev=at==0?0:rows.get(at-1).id;
                        Row added=action==1?null:new Row(action==0?db.reserve(doc,1):removed.id,0,0,1+rng.nextInt(39),rng.nextInt(400));
                        if(added!=null)rows.add(at,new Row(added,0,0,revision+1,revision+1));
                        long head=rows.isEmpty()?0:rows.get(0).id,tail=rows.isEmpty()?0:rows.get(rows.size()-1).id;
                        db.commit(doc,revision,head,tail,rows.size(),w->{if(removed!=null)w.remove(removed.id);if(added!=null)insert(w,added,prev);});revision++;
                        for(int j=0;j<rows.size();j++){Row r=rows.get(j);rows.set(j,new Row(r,j==0?0:rows.get(j-1).id,j+1==rows.size()?0:rows.get(j+1).id,le(r.metadata).getLong(24),le(r.metadata).getLong(32)));}
                        compareAt(view(review),new Source(rows),rows.stream().map(r->r.id).toList(),revision);
                        check(review.counters()[0]==1,"randomized edit without catalog rebuild");
                    }
                    // >256 groups: canonical commit succeeds, old native generation is retired.
                    long bigId=db.reserve(doc,1),prev=rows.isEmpty()?0:rows.get(rows.size()-1).id;
                    Row big=new Row(bigId,prev,0,17000,20000);
                    db.commit(doc,revision,rows.isEmpty()?bigId:rows.get(0).id,bigId,rows.size()+1,w->insert(w,big,prev));
                    stale(()->view(review));finalRevision=revision+1;
                }
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                    check(review.counters()[0]==1&&le(view(review)).getLong(16)==finalRevision,"overflow canonical recovery");
                    var bigView=review.completeViewport(1,2,3,20000,-100,20100,100,()->false);
                    check(bigView.packets().getInt(12)>0,"committed long stroke survived derived failure");
                }
            }
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),false);
                DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                check(db.selected().equals(doc)&&review.counters()[0]==0&&le(view(review)).getLong(16)==finalRevision,"real SQLite reopen");
            }
            System.out.println("PASS actual DocumentDatabase + host SQLite: rollback, reservation, append, idempotent retry, multi-row remove/replace, geometry identity restore, durable reopen, Clear stale/rebuild, 64 randomized exact edit comparisons, >256-group edit overflow + canonical recovery, selected document preserved");
        } finally {cleanup(root);}
    }
}
