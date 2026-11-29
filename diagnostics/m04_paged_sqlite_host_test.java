package com.infinipaint.storage;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.ArrayList;
import java.util.List;
import java.util.UUID;
import java.util.Random;
import java.util.HashSet;
import java.util.concurrent.atomic.AtomicInteger;
import java.io.ByteArrayOutputStream;
import static com.infinipaint.storage.SpanJniHostTest.*;
import static com.infinipaint.storage.SpanSqliteHostTest.*;
final class PagedSqliteHostTest {
    static int append(DocumentDatabase.PagedEditor editor,Row r){return editor.append(r.header,r.raw.length/36,i->Arrays.copyOfRange(r.raw,i*CHUNK,Math.min(r.raw.length,(i+1)*CHUNK)));}
    static void state(DocumentDatabase.PagedEditor e,long visible,long durable,long count){long[] s=e.state();check(s[0]==visible&&s[1]==durable&&s[4]==count&&s[7]==visible-durable,"paged state "+Arrays.toString(s));}
    static void canonical(DocumentDatabase db,UUID doc,long rev,List<Row> rows){
        db.load(doc,Math.max(100,rows.size()),1L<<20,new DocumentDatabase.Restore(){int index;Row row;ByteArrayOutputStream raw;
            public void begin(UUID id,long revision,long ceiling,long count){check(id.equals(doc)&&revision==rev&&count==rows.size()&&ceiling>=count,"canonical root");}
            public void stroke(long id,long prev,long next,long content,long geometry,int samples,byte[] header){row=rows.get(index);check(id==row.id&&prev==(index==0?0:rows.get(index-1).id)&&next==(index+1==rows.size()?0:rows.get(index+1).id)&&content>=geometry&&geometry>0&&content<=rev&&samples==row.raw.length/36&&Arrays.equals(header,row.header),"canonical metadata");raw=new ByteArrayOutputStream();}
            public void chunk(byte[] bytes){raw.writeBytes(bytes);}
            public void endStroke(){check(Arrays.equals(row.raw,raw.toByteArray()),"canonical samples");index++;}
        });
    }
    static native long[] eraserOracle(long[] ids,byte[][] headers,byte[][] raw,double[] path,double tolerance);
    static long[] oracle(List<Row> rows,double[] path,double tolerance){
        long[] ids=rows.stream().mapToLong(r->r.id).toArray();
        byte[][] headers=rows.stream().map(r->r.header).toArray(byte[][]::new),raw=rows.stream().map(r->r.raw).toArray(byte[][]::new);
        long[] result=eraserOracle(ids,headers,raw,path,tolerance);check(result!=null,"whole-record eraser oracle");return result;
    }
    static void exactEraser(Path root)throws Exception{
        Path dir=Files.createDirectory(root.resolve("eraser-derived"));var rng=new Random(13792);
        // Non-sequential IDs, exact overlapping strokes, partially overlapping
        // pressure traces, translated strokes, offscreen records and a long one.
        var rows=new ArrayList<Row>();rows.add(new Row(51,0,0,17,0));rows.add(new Row(3,0,0,17,0));
        for(int i=0;i<15;i++){var row=new Row(5+i*2,0,0,1+rng.nextInt(48),rng.nextInt(55)-20);le(row.header).putDouble(64,4.25+rng.nextInt(5)).putDouble(72,-8.5+rng.nextInt(5));rows.add(row);}
        rows.add(new Row(2,0,0,17,0));rows.add(new Row(60,0,0,4097,30000));
        for(int i=0;i<80;i++)rows.add(new Row(100+i,0,0,3,100000+i*100));
        try(DocumentDatabase db=DocumentDatabase.open(root.resolve("eraser.sqlite").toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,179);db.commit(doc,0,rows.get(0).id,rows.get(rows.size()-1).id,rows.size(),w->{long prev=0;for(Row row:rows){insert(w,row,prev);prev=row.id;}});
            try(var review=db.prepareSpanReview(dir.toFile(),doc,()->false);var e=db.preparePagedEditor(review,32)){
                long revision=1;int hit=0,miss=0,total=0;
                var paths=new ArrayList<double[]>();paths.add(new double[]{4.25,-8.5});paths.add(new double[]{-20,-12,70,-4});paths.add(new double[]{34100.25,3.75});paths.add(new double[]{50000,50000});
                for(int i=0;i<64;i++){int n=1+rng.nextInt(4);double[] path=new double[n*2];for(int j=0;j<n;j++){path[2*j]=rng.nextInt(100)-35;path[2*j+1]=rng.nextInt(24)-16;}paths.add(path);}
                for(int i=0;i<paths.size();i++){
                    var path=paths.get(i);double tolerance=i==0?0:i%4*.8;long[] selected=oracle(rows,path,tolerance);var removed=new HashSet<Long>();for(long id:selected)removed.add(id);
                    if(i==0)check(selected.length==1&&selected[0]==2,"topmost exact overlap only");
                    if(i==2)check(removed.contains(60L),"long stroke targeted hit");
                    long beforeSamples=review.counters()[5];
                    check(e.erase(path,tolerance,()->false)==0,"paged exact erase "+i);
                    if(selected.length==0){miss++;state(e,revision,revision,rows.size());check(e.drain()==0,"no-op no save");}
                    else{
                        hit++;total+=selected.length;state(e,revision+1,revision,rows.size()-selected.length);check(e.drain()==1,"erase group persisted");revision++;
                        canonical(db,doc,revision,rows.stream().filter(r->!removed.contains(r.id)).toList());
                        check(e.command(1,null)==0&&e.drain()==1,"undo exact erase");revision++;canonical(db,doc,revision,rows);
                    }
                    // Local query never replays the 80 unrelated offscreen strokes.
                    check(review.counters()[0]==1,"no rebuild on eraser or undo");
                    if(i==3)check(review.counters()[5]==beforeSamples,"empty spatial hit reads no canonical samples");
                }
                long before=revision;AtomicInteger polls=new AtomicInteger();
                try{e.erase(new double[]{-25,-10,60,0},2,()->polls.incrementAndGet()>70);throw new AssertionError("expected cancellation");}catch(IllegalStateException expected){check(polls.get()>70,"late cancellation");}
                state(e,before,before,rows.size());canonical(db,doc,before,rows);check(e.drain()==0,"cancel no pending save");
                try{e.erase(new double[]{Double.NaN,0},1,()->false);throw new AssertionError("invalid path accepted");}catch(IllegalStateException expected){}
                check(e.erase(new double[]{0,0,1},1,()->false)==2,"odd path rejected");state(e,before,before,rows.size());
                // Force a bounded work rejection after reading real geometry.
                // The entire canonical document and pending history stay intact.
                double[] huge=new double[8192];for(int i=0;i<huge.length;i+=2){huge[i]=30000+(i%2==0?i/2.:0);huge[i+1]=-8.5;}
                check(e.erase(huge,1,()->false)==4,"bounded eraser work rejects all-or-nothing");state(e,before,before,rows.size());check(e.drain()==0,"overflow no pending save");
                check(e.erase(new double[]{50000,50000},1,()->false)==0,"recovery after failure");
                check(hit>10&&miss>0&&total>10,"meaningful oracle campaign");
                System.out.println("PASS storage-backed eraser: "+paths.size()+" independent whole-record oracle gestures, "+hit+" hits / "+miss+" misses / "+total+" selected stroke removals, topmost overlap, long span, translated pressure, exact undo and canonical bytes, late cancel, invalid input, bounded work rejection and recovery");
            }
        }
    }
    static void wideEraser(Path root)throws Exception{
        Path dir=Files.createDirectory(root.resolve("wide-derived"));var rows=new ArrayList<Row>();
        for(int i=1;i<=9001;i++){var row=new Row(i,0,0,1,0);le(row.header).putDouble(64,0).putDouble(72,0);le(row.raw).putDouble(0,i==1?7000:i==9001?5000:0).putDouble(8,i==1?7000:5000).putFloat(24,.8f);rows.add(row);}
        try(DocumentDatabase db=DocumentDatabase.open(root.resolve("wide.sqlite").toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,rows.size());db.commit(doc,0,1,rows.size(),rows.size(),w->{long prev=0;for(Row row:rows){insert(w,row,prev);prev=row.id;}});
            try(var review=db.prepareSpanReview(dir.toFile(),doc,()->false);var e=db.preparePagedEditor(review,32)){
                double[] path={0,0,10000,10000};long[] selected=oracle(rows,path,1);check(selected.length==2,"wide oracle two hits "+Arrays.toString(selected));
                check(e.erase(path,1,()->false)==0,"wide erase admitted");state(e,2,1,8999);check(e.drain()==1,"wide durable");
                canonical(db,doc,2,rows.stream().filter(r->r.id!=1&&r.id!=9001).toList());
                check(e.command(1,null)==0&&e.drain()==1,"wide undo");canonical(db,doc,3,rows);
                System.out.println("PASS 9,001-candidate multi-page eraser, exact two selected records and durable undo");
            }
        }
    }
    static void manySelected(Path root)throws Exception{
        Path dir=Files.createDirectory(root.resolve("many-derived"));var rows=new ArrayList<Row>();
        for(int i=1;i<=4200;i++){var row=new Row(i,0,0,1,0);le(row.header).putDouble(64,0).putDouble(72,0);le(row.raw).putDouble(0,i*10.).putDouble(8,0).putFloat(24,.8f);rows.add(row);}
        try(DocumentDatabase db=DocumentDatabase.open(root.resolve("many.sqlite").toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,rows.size());db.commit(doc,0,1,rows.size(),rows.size(),w->{long prev=0;for(Row row:rows){insert(w,row,prev);prev=row.id;}});
            try(var review=db.prepareSpanReview(dir.toFile(),doc,()->false);var e=db.preparePagedEditor(review,32)){
                double[] path={0,0,42010,0};long[] selected=oracle(rows,path,1);check(selected.length==4200,"many selected oracle "+selected.length);
                check(e.erase(path,1,()->false)==0,"4200 selected erase admitted");state(e,2,1,0);check(e.drain()==1,"many durable");canonical(db,doc,2,List.of());
                check(e.command(1,null)==0&&e.drain()==1,"many undo");canonical(db,doc,3,rows);
                System.out.println("PASS 4,200 selected strokes in one atomic erase and durable exact undo");
            }
        }
    }
    public static void main(String[] args)throws Exception {
        Path root=Files.createTempDirectory("ip-paged-sqlite-");Path dir=Files.createDirectory(root.resolve("derived"));UUID doc;
        var a=new Row(7,0,2,17,0);var b=new Row(2,7,9,33,20);var c=new Row(9,2,0,5,200);var rows=new ArrayList<>(List.of(a,b,c));
        try {
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),true)){
                doc=db.createDocument();db.reserve(doc,9);db.commit(doc,0,7,9,3,w->{insert(w,a,0);insert(w,b,7);insert(w,c,2);});db.select(doc);
                DocumentDatabase.SpanReview review=db.prepareSpanReview(dir.toFile(),doc,()->false);
                try(DocumentDatabase.PagedEditor e=db.preparePagedEditor(review,64)){
                    state(e,1,1,3);var d=new Row(e.state()[6],0,0,13,300);check(append(e,d)==0,"append D");rows.add(d);
                    var f=new Row(e.state()[6],0,0,21,400);check(append(e,f)==0,"append F");rows.add(f);
                    state(e,3,1,5);canonical(db,doc,1,List.of(a,b,c));check(e.command(1,null)==0,"pending undo");state(e,4,1,4);check(e.command(2,null)==0,"pending redo");state(e,5,1,5);
                    check(e.drain()==4,"ordered durable saves");state(e,5,5,5);canonical(db,doc,5,rows);check(le(view(review)).getLong(16)==5&&review.counters()[0]==1,"local generation");
                    check(e.command(4,new long[]{b.id,d.id})==0,"grouped remove");check(e.drain()==1,"remove save");canonical(db,doc,6,List.of(a,c,f));
                    check(e.command(1,null)==0&&e.drain()==1,"undo group");canonical(db,doc,7,rows);
                    check(e.command(2,null)==0&&e.drain()==1,"redo group");canonical(db,doc,8,List.of(a,c,f));
                    long burned=e.state()[6];var bad=new Row(burned,0,0,2000,0);
                    try{e.append(bad.header,bad.raw.length/36,i->{if(i==1)throw new IllegalArgumentException("late append fault");return Arrays.copyOfRange(bad.raw,0,CHUNK);});throw new AssertionError("expected fault");}catch(IllegalArgumentException expected){check(expected.getMessage().equals("late append fault"),"callback exception");}
                    state(e,8,8,3);check(e.state()[6]>burned,"failed append burns ID");canonical(db,doc,8,List.of(a,c,f));
                    check(e.command(3,null)==0&&e.drain()==1,"clear");canonical(db,doc,9,List.of());stale(()->view(review));
                    check(e.command(1,null)==0&&e.drain()==1,"undo Clear");canonical(db,doc,10,List.of(a,c,f));state(e,10,10,3);
                } finally {review.close();}
                try(var reopened=db.prepareSpanReview(dir.toFile(),doc,()->false)){check(le(view(reopened)).getLong(16)==10,"rebuild after Clear");}
            }
            try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),false);var review=db.prepareSpanReview(dir.toFile(),doc,()->false)){
                check(db.selected().equals(doc)&&review.counters()[0]==0&&le(view(review)).getLong(16)==10,"durable reopen");
                canonical(db,doc,10,List.of(a,c,rows.get(4)));
            }
            exactEraser(root);wideEraser(root);manySelected(root);
            System.out.println("PASS paged native owner + actual Java canonical writer + host SQLite: pending append/undo/redo, ordered saves, grouped remove/undo/redo, late input callback fault, burned ID, Clear/undo, exact canonical bytes and durable reopen");
        } finally {cleanup(root);}
    }
}
