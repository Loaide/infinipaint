package com.infinipaint.storage;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayDeque;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;
import java.util.concurrent.RejectedExecutionException;
import static com.infinipaint.storage.SpanJniHostTest.*;

/** Real SQLite -> actual SpanReview -> JNI exchange. GL owner is a separate
 * host thread; this fixture checks ownership/tickets, not driver behavior. */
final class ViewportCoordinatorTest {
    static native long[] claim();
    static native boolean retire(boolean commit);
    static native long[] claimOrdered();
    static native boolean retireOrdered(boolean commit);
    static long requestOrdered(ViewportCoordinator.Intent i){return SpanPort.exchangeRequest(i.doc().getMostSignificantBits(),i.doc().getLeastSignificantBits(),i.revision(),i.scene(),i.camera(),i.context(),i.x(),i.y(),i.zoom(),i.width(),i.height());}
    static void orderedSlices(DocumentDatabase.SpanReview review,UUID doc)throws Exception{
        var i=intent(doc,1,30000,1,0);long serial=requestOrdered(i);long n=0,verts=0;
        while(true){
            android.database.sqlite.SQLiteDatabase.beforeEndForTest(()->check(claimOrdered()==null,"ordered prefix private until transaction end"));
            int r=review.stageOrderedSlice(i,serial,()->false);
            check(r==SpanPort.MORE||r==SpanPort.READY,"ordered slice result");
            long[] p=other(ViewportCoordinatorTest::claimOrdered);
            check(p!=null&&p[0]==1&&p[2]==n,"ordered range sequence");
            check(review.stageOrderedSlice(i,serial,()->false)==SpanPort.BUSY,"GL credit enforced");
            boolean end=p[1]==1;check(end==(r==SpanPort.READY),"explicit EOF");
            check(other(()->retireOrdered(true))==end,"no prefix commit");
            if(end)break;
            verts+=p[3];++n;check(n<1000,"bounded traversal");
        }
        check(n>1&&verts>0,"multi-page source");SpanPort.exchangeCancel();SpanPort.exchangeCollect();
        // Cancel after a successful prefix, then inject failure after the next
        // transaction has prepared a private native page but before commit.
        serial=requestOrdered(i);check(review.stageOrderedSlice(i,serial,()->false)==SpanPort.MORE,"prefix staged");
        check(other(ViewportCoordinatorTest::claimOrdered)!=null&&!other(()->retireOrdered(true)),"prefix not committed");
        android.database.sqlite.SQLiteDatabase.beforeEndForTest(()->{check(claimOrdered()==null,"late page remains private");throw new android.database.sqlite.SQLiteException("ordered transaction fault");});
        try{review.stageOrderedSlice(i,serial,()->false);throw new AssertionError("fault accepted");}
        catch(android.database.sqlite.SQLiteException expected){check(expected.getMessage().contains("ordered transaction fault"),"fault provenance");}
        check(other(ViewportCoordinatorTest::claimOrdered)==null,"no failed range published");SpanPort.exchangeCancel();SpanPort.exchangeCollect();
        serial=requestOrdered(i);check(review.stageOrderedSlice(i,serial,()->false)==SpanPort.MORE,"restart after failure");
        long[] p=other(ViewportCoordinatorTest::claimOrdered);check(p!=null&&p[2]==0,"restart begins at range zero");
        SpanPort.exchangeCancel();check(!other(()->retireOrdered(true)),"cancelled claimed prefix never commits");SpanPort.exchangeCollect();
        System.out.printf("PASS ordered native range lease: %d pages, %d vertices, pinned per-page transaction, GL credit, terminal-only commit, late read fault, cancel and restart%n",n,verts);
    }
    static final class Queue implements java.util.concurrent.Executor {
        final ArrayDeque<Runnable> q=new ArrayDeque<>();int peak=0;boolean reject;
        public synchronized void execute(Runnable r){if(reject)throw new RejectedExecutionException("test rejected post");q.add(r);peak=Math.max(peak,q.size());}
        synchronized int size(){return q.size();}
        void one(){Runnable r;synchronized(this){r=q.remove();}r.run();}
        void drain(){int n=0;while(size()!=0){one();check(++n<20,"unbounded scheduling loop");}}
    }
    static <T> T other(java.util.function.Supplier<T> f)throws Exception{
        var out=new AtomicReference<T>();var error=new AtomicReference<Throwable>();
        Thread t=new Thread(()->{try{out.set(f.get());}catch(Throwable e){error.set(e);}});t.start();t.join();
        if(error.get()!=null)throw new AssertionError("other thread",error.get());return out.get();
    }
    static ViewportCoordinator.Intent intent(UUID doc,long revision,long camera,long context,double x){return new ViewportCoordinator.Intent(doc,revision,1,camera,context,x,-100,1,128,256);}
    static void coldMoving(DocumentDatabase.SpanReview review,UUID doc)throws Exception{
        Queue q=new Queue();AtomicInteger wakes=new AtomicInteger(),reads=new AtomicInteger();
        ViewportCoordinator c=new ViewportCoordinator(q,()->{reads.incrementAndGet();return review;},
                wakes::incrementAndGet,e->{throw new AssertionError(e);},()->{},true);
        c.request(intent(doc,1,34000,4,0));
        android.database.sqlite.SQLiteDatabase.beforeEndForTest(()->{
            for(int i=1;i<=32;i++)c.request(intent(doc,1,34000+i,4,i));
            check(claim()==null,"moving camera cannot use private margin");
        });
        q.drain();c.frameStarted();
        long[] first=other(ViewportCoordinatorTest::claim);
        check(first!=null&&first[2]==34000&&first[4]==6&&first[5]==1&&reads.get()==1,"motion during read preserves first cold compact ticket");
        int wakeBase=wakes.get();
        for(int i=1;i<=32;i++)c.request(intent(doc,1,34100+i,4,i));
        check(q.size()==0&&wakes.get()==wakeBase,"moving during upload waits for GL credit without polls");
        check(other(()->retire(true)),"motion preserves first complete margin");
        c.released();q.drain();
        check(q.size()==0&&reads.get()==1&&wakes.get()==wakeBase&&other(ViewportCoordinatorTest::claim)==null,
                "confirmed installed margin satisfies newest target without further work");
        // Simulate loss of the candidate at upload. Without a successful
        // publication the trailing target must not be counted as covered.
        c.request(intent(doc,1,34200,4,100000));q.drain();c.frameStarted();
        long[] lost=other(ViewportCoordinatorTest::claim);
        check(lost!=null&&lost[2]==34200,"cold candidate away from installed base");
        c.request(intent(doc,1,34201,4,100008));c.request(intent(doc,1,34202,4,100032));
        check(q.size()==0&&!other(()->retire(false)),"failed publication with newest target pending");
        c.released();q.drain();c.frameStarted();long[] newest=other(ViewportCoordinatorTest::claim);
        check(newest!=null&&newest[2]==34202&&reads.get()==3,"only newest unproven target reissued on credit");
        check(other(()->retire(true)),"follow-up commits");c.released();q.drain();c.cancel();q.drain();
        check(q.peak==1,"bounded cold callback queue");
        System.out.println("PASS cold camera: one build during movement, no upload polling, newest-only follow-up after failed install");
    }
    static void warmCoverage(DocumentDatabase.SpanReview review,UUID doc)throws Exception{
        Queue q=new Queue();AtomicInteger wakes=new AtomicInteger(),reads=new AtomicInteger();
        ViewportCoordinator c=new ViewportCoordinator(q,()->{reads.incrementAndGet();return review;},
                wakes::incrementAndGet,e->{throw new AssertionError(e);},()->{},true);
        c.request(intent(doc,1,31000,2,0));q.drain();c.frameStarted();
        long[] base=other(ViewportCoordinatorTest::claim);
        check(base!=null&&base[2]==31000&&base[4]==6&&base[5]==1,"warm compact base claimed");
        check(other(()->retire(true)),"warm base installed");
        c.released();q.drain();
        int wakeBase=wakes.get();long wires=review.counters()[16];
        for(int i=0;i<1000;i++)
            check(c.request(intent(doc,1,31001+i,2,(i%33)),false),"full margin including its outer edge");
        check(q.size()==0&&reads.get()==1&&wakes.get()==wakeBase&&review.counters()[16]==wires,"covered movement issues no demand or wake");
        check(!c.request(intent(doc,1,33000,2,33),false)&&q.size()==0,"uncovered movement may defer");
        c.request(intent(doc,1,33001,2,100000));q.drain();c.frameStarted();
        check(other(ViewportCoordinatorTest::claim)!=null,"uncovered claim");
        int beforeReturn=wakes.get();
        check(c.request(intent(doc,1,33002,2,32),false),"return to installed coverage during obsolete claim");
        check(!other(()->retire(true)),"obsolete claim cannot replace installed coverage");
        c.released();q.drain();
        check(reads.get()==2&&wakes.get()==beforeReturn,"return only reclaims obsolete work");
        check(!c.request(intent(doc,2,33003,2,0),false),"revision mismatch cannot reuse installed base");
        check(!c.request(intent(doc,1,33004,3,0),false),"context mismatch cannot reuse installed base");
        c.cancel();q.drain();
        System.out.println("PASS production warm camera: full margin, no redundant demand or wake, obsolete claim rejected, revision and context pinned");
    }
    public static void main(String[] args)throws Exception{
        Path root=Files.createTempDirectory("ip-viewport-coordinator-");Path derived=Files.createDirectory(root.resolve("derived"));
        try(DocumentDatabase db=DocumentDatabase.open(root.resolve("canonical.sqlite").toFile(),true)){
            UUID doc=db.createDocument();db.reserve(doc,1);Row a=new Row(1,0,0,4097,0);
            db.commit(doc,0,1,1,1,w->SpanSqliteHostTest.insert(w,a,0));
            try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),doc,()->false)){
                // Directly exercise the JNI provenance gate with a real, complete
                // empty query. Its wire header alone cannot prove spatial coverage.
                var emptyProof=review.completeViewport(1,1,1,100000,100000,100128,100064,()->false);
                byte[] emptyBytes=new byte[emptyProof.packets().remaining()];emptyProof.packets().get(emptyBytes);
                long proofSerial=SpanPort.exchangeRequest(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,1,1,1,0,0,1,128,64);
                check(proofSerial>0&&SpanPort.exchangeStage(proofSerial,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,1,1,1,
                        emptyProof.minX,emptyProof.minY,emptyProof.maxX,emptyProof.maxY,emptyBytes)==SpanPort.INVALID,"disjoint empty proof rejected");
                check(SpanPort.exchangeStage(proofSerial,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,2,1,1,0,0,128,64,emptyBytes)==SpanPort.INVALID,"scene provenance rejected");
                check(other(ViewportCoordinatorTest::claim)==null,"no publication for wrong coverage");SpanPort.exchangeCancel();SpanPort.exchangeCollect();
                // A complete native wire is PRIVATE until successful SQL
                // transaction end. Fail there, supersede there, and retry.
                var failureIntent=intent(doc,1,20001,1,0);
                long beforeBuilds=review.counters()[16];
                long lease=SpanPort.exchangeRequest(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,1,20001,1,0,-100,1,128,256);
                android.database.sqlite.SQLiteDatabase.beforeEndForTest(()->{
                    check(claim()==null,"wire must not publish before transaction end");
                    throw new android.database.sqlite.SQLiteException("injected read transaction end failure");
                });
                try{review.stageViewport(failureIntent,lease,()->false,false);throw new AssertionError("read transaction failure accepted");}
                catch(android.database.sqlite.SQLiteException expected){check(expected.getMessage().contains("injected"),"read failure provenance");}
                check(review.counters()[14]==0&&review.counters()[16]==beforeBuilds+1&&other(ViewportCoordinatorTest::claim)==null,"failed read discards native lease");
                SpanPort.exchangeCancel();SpanPort.exchangeCollect();
                long obsolete=SpanPort.exchangeRequest(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,1,20001,1,0,-100,1,128,256);
                android.database.sqlite.SQLiteDatabase.beforeEndForTest(()->{
                    check(claim()==null,"still private before supersession");SpanPort.exchangeCancel();
                });
                check(review.stageViewport(failureIntent,obsolete,()->false,false)==SpanPort.OBSOLETE&&review.counters()[14]==0&&review.counters()[16]==beforeBuilds+2&&other(ViewportCoordinatorTest::claim)==null,"superseded native lease never publishes");
                SpanPort.exchangeCollect();
                long retry=SpanPort.exchangeRequest(doc.getMostSignificantBits(),doc.getLeastSignificantBits(),1,1,20001,1,0,-100,1,128,256);
                check(review.stageViewport(failureIntent,retry,()->false,false)==SpanPort.READY&&review.counters()[14]==0,"retry complete wire retired");
                check(other(ViewportCoordinatorTest::claim)!=null&&other(()->retire(true)),"retry publishes once");SpanPort.exchangeCancel();SpanPort.exchangeCollect();
                System.out.println("PASS native wire lease: pre-commit privacy, read transaction failure, supersession at transaction end, zero retained wire, exact retry");
                orderedSlices(review,doc);
                try{intent(doc,1,1,1,1e30);throw new AssertionError("collapsed window accepted");}catch(IllegalArgumentException expected){}
                Queue queue=new Queue();AtomicInteger wakes=new AtomicInteger(),failures=new AtomicInteger(),reads=new AtomicInteger();
                AtomicReference<Runnable> duringQuery=new AtomicReference<>();
                ViewportCoordinator c=new ViewportCoordinator(queue,()->{reads.incrementAndGet();Runnable r=duringQuery.getAndSet(null);if(r!=null)r.run();return review;},wakes::incrementAndGet,e->failures.incrementAndGet());
                // 10,000 camera requests coalesce into one callback and one read.
                other(()->{for(int i=1;i<=10000;i++)c.request(intent(doc,1,i,1,i==10000?0:100000));return true;});
                check(queue.size()==1&&wakes.get()==1,"latest-intent callback and frame-wake coalescing");queue.drain();
                c.frameStarted();
                long[] first=other(ViewportCoordinatorTest::claim);
                check(first!=null&&first[1]==1&&first[2]==10000&&first[3]==1&&first[4]>0&&reads.get()==1,"latest complete batch identity");
                // A new intent while GL holds an obsolete claim must not requery
                // repeatedly. Credit release schedules exactly one continuation.
                other(()->{c.request(intent(doc,1,10001,1,100000));return true;});queue.drain();
                check(reads.get()==1&&queue.size()==0,"no query or polling while GL owns credit");
                check(!other(()->retire(true)),"stale claimed batch cannot commit");c.released();queue.drain();
                c.frameStarted();long[] empty=other(ViewportCoordinatorTest::claim);
                check(empty!=null&&empty[2]==10001&&empty[4]==0,"empty complete viewport commits");
                check(other(()->retire(true)),"current empty publication");c.released();queue.drain();
                // Replace request after worker has reserved a slot but before
                // the canonical query. No old revision/camera may be published.
                duringQuery.set(()->c.request(intent(doc,1,10003,2,0)));
                c.request(intent(doc,1,10002,1,0));queue.drain();
                c.frameStarted();long[] newest=other(ViewportCoordinatorTest::claim);
                check(newest!=null&&newest[2]==10003&&newest[3]==2,"context supersession while worker busy");
                c.cancel();check(!other(()->retire(true)),"cancel active claim");c.released();queue.drain();
                check(other(ViewportCoordinatorTest::claim)==null,"cancel no ready result");
                // Wrong UUID and wrong revision are explicit failures, never
                // stamped onto bytes from a different canonical snapshot.
                c.request(intent(UUID.randomUUID(),1,10004,2,0));queue.drain();
                c.request(intent(doc,2,10005,2,0));queue.drain();
                check(failures.get()==2&&other(ViewportCoordinatorTest::claim)==null,"UUID and revision failure closed");
                // A real canonical edit supersedes the old revision.
                db.reserve(doc,1);Row b=new Row(2,1,0,5,20);
                db.commit(doc,1,1,2,2,w->SpanSqliteHostTest.insert(w,b,1));
                c.request(intent(doc,1,10006,2,0));queue.drain();check(failures.get()==3,"old revision rejected after edit");
                c.request(intent(doc,2,10007,2,0));queue.drain();c.frameStarted();long[] edited=other(ViewportCoordinatorTest::claim);
                check(edited!=null&&edited[1]==2&&edited[2]==10007&&edited[4]>0,"new revision complete");
                check(other(()->retire(true)),"new revision committed");c.released();queue.drain();
                // Rejected executor posts invalidate the intent and report the
                // failure, instead of permanently retaining a posted flag.
                queue.reject=true;c.request(intent(doc,2,10008,2,0));check(failures.get()==4,"rejected post surfaced");
                queue.reject=false;c.request(intent(doc,2,10009,2,0));queue.drain();c.frameStarted();check(other(ViewportCoordinatorTest::claim)!=null,"retry after rejected post");
                check(other(()->retire(true)),"retry committed");c.released();queue.drain();c.cancel();queue.drain();
                 check(queue.peak==1&&wakes.get()<20,"bounded callback queue and wake coalescing");
                 System.out.println("PASS viewport coordinator: query provenance and collapsed window rejection, 10000 coalesced intents, one pending callback, GL credit backpressure, stale claim, empty view, context supersession, cancel, UUID/revision rejection, canonical edit, rejected post recovery; worker reads="+reads.get()+" failures="+failures.get()+" wakeups="+wakes.get());
             }
             // Cancel drops demand, not installed proof. A different document
             // cannot accidentally hit the exact expanded base committed above.
             UUID compactDoc=db.createDocument();db.reserve(compactDoc,1);
             Row dot=new Row(1,0,0,1,48);le(dot.raw).putFloat(24,.8f);
             db.commit(compactDoc,0,1,1,1,w->SpanSqliteHostTest.insert(w,dot,0));
             try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),compactDoc,()->false)){
                 warmCoverage(review,compactDoc);
                 coldMoving(review,compactDoc);
             }
        }finally{cleanup(root);}
    }
}
