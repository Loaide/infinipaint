package com.infinipaint.storage;

import static org.junit.Assert.*;
import android.database.sqlite.SQLiteException;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Test;
import org.junit.runner.RunWith;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Comparator;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicReference;

/** Actual Android SQLite instrumentation, not the desktop Java source fixture. */
@RunWith(AndroidJUnit4.class)
public final class SpanReviewTest {
    private static byte[] header() {
        return ByteBuffer.allocate(80).order(ByteOrder.LITTLE_ENDIAN).putInt(1).putInt(1).putInt(1).putInt(1).putInt(2).putFloat(1.9f)
                .putDouble(1).putDouble(.007).putDouble(1).putFloat(.2f).putFloat(.3f).putFloat(.8f).putFloat(.5f).putDouble(4.25).putDouble(-8.5).array();
    }
    private static void insert(DocumentDatabase.Writer w,long id,long prev,int n,double x) {
        ByteBuffer b=ByteBuffer.allocate(n*36).order(ByteOrder.LITTLE_ENDIAN);
        for(int i=0;i<n;i++) b.putDouble(x+i).putDouble((i%57)*.25).putDouble(1+i/5*.001).putFloat((i%101)/100f).putFloat(0).putFloat(0);
        byte[] raw=b.array();w.insertAfter(id,prev,header(),n,i->Arrays.copyOfRange(raw,i*DocumentDatabase.CHUNK_BYTES,Math.min(raw.length,(i+1)*DocumentDatabase.CHUNK_BYTES)));
    }
    private static byte[] bytes(DocumentDatabase.SpanBatch b) {ByteBuffer p=b.packets();assertTrue(p.isReadOnly());byte[] out=new byte[p.remaining()];p.get(out);return out;}
    @Test public void pinnedSourceReopenDirectSeekAndStaleRevision() throws Exception {
        Path dir=Files.createTempDirectory(InstrumentationRegistry.getInstrumentation().getTargetContext().getCacheDir().toPath(),"span-review-");
        Path derived=Files.createDirectory(dir.resolve("derived"));
        try {
            UUID id;byte[] expected;DocumentDatabase.SpanReview retired;
            try(DocumentDatabase db=DocumentDatabase.open(dir.resolve("canonical.sqlite").toFile(),true)) {
                id=db.createDocument();assertEquals(1L,db.reserve(id,16));db.commit(id,0,2,9,3,w->{insert(w,2,0,17,0);insert(w,7,2,33,20);insert(w,9,7,4097,30000);});
                UUID other=db.createDocument();db.select(other);
                try(DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),id,()->false)) {
                    DocumentDatabase.SpanBatch batch=review.query(1,2,3,-100,-100,100,100,128,512,()->false);
                    assertTrue(batch.matches(id,1,1,2,3));assertFalse(batch.matches(id,1,1,3,3));
                    assertEquals(0x31565049,batch.packets().getInt());assertEquals(1,review.counters()[0]);expected=bytes(batch);
                    var full=review.completeViewport(1,2,3,-100,-100,35000,100,()->false);
                    assertTrue(full.matches(id,1,1,2,3));assertEquals(2,full.packets().getInt(4));assertTrue(full.packets().getInt(12)>512);
                    assertThrows(IllegalStateException.class,()->review.completeViewport(1,2,3,-100,-100,35000,100,()->true));
                    assertArrayEquals(bytes(full),bytes(review.completeViewport(1,2,3,-100,-100,35000,100,()->false)));

                    long raw=review.counters()[4];assertArrayEquals(expected,bytes(review.query(1,3,3,-100,-100,100,100,128,512,()->false)));assertEquals(raw,review.counters()[4]);
                    assertThrows(IllegalStateException.class,()->review.query(1,4,3,-100,-100,100,100,1,512,()->false));
                    AtomicReference<Throwable> error=new AtomicReference<>();Thread t=new Thread(()->{try{review.counters();}catch(Throwable e){error.set(e);}});t.start();t.join();assertTrue(error.get() instanceof IllegalStateException);
                    assertEquals(other,db.selected());assertThrows(IllegalStateException.class,()->db.prepareSpanReview(derived.toFile(),id,()->false));
                }
                retired=db.prepareSpanReview(derived.toFile(),id,()->false);assertEquals(0,retired.counters()[0]);
                assertArrayEquals(expected,bytes(retired.query(1,2,3,-100,-100,100,100,128,512,()->false)));
                assertThrows(IllegalArgumentException.class,()->db.commit(id,1,2,9,2,w->{w.remove(7);throw new IllegalArgumentException("rollback");}));
                assertArrayEquals(expected,bytes(retired.query(1,2,3,-100,-100,100,100,128,512,()->false)));
                db.commit(id,1,2,10,4,w->insert(w,10,9,5,100000));
                assertTrue(retired.query(1,2,3,-100,-100,100,100,128,512,()->false).matches(id,2,1,2,3));
                assertEquals(0,retired.counters()[0]);
                // Closing the owner automatically releases the native lease.
            }
            try(DocumentDatabase db=DocumentDatabase.open(dir.resolve("canonical.sqlite").toFile(),false);
                DocumentDatabase.SpanReview review=db.prepareSpanReview(derived.toFile(),id,()->false)) {
                assertEquals(0,review.counters()[0]);var b=review.query(2,1,1,-100,-100,100,100,128,512,()->false);
                assertTrue(b.matches(id,2,2,1,1));assertEquals(2,b.packets().getLong(16));
                db.commit(id,2,0,0,0,DocumentDatabase.Writer::clear);assertThrows(SQLiteException.class,()->review.query(1,2,3,-100,-100,100,100,128,512,()->false));
            }
        } finally {try(var files=Files.walk(dir)){for(Path path:files.sorted(Comparator.reverseOrder()).toList())Files.delete(path);}}
    }
}
