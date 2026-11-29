package com.infinipaint.storage;

import android.content.Context;
import android.util.Log;
import androidx.test.platform.app.InstrumentationRegistry;
import org.junit.Assume;
import org.junit.Test;
import java.io.File;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.UUID;
import static org.junit.Assert.*;

/** Explicit, fresh isolated verification-package fixture. No owner-data migration or deletion. */
public final class StageBDeviceFixtureTest {
    private static byte[] header(int i) {
        return ByteBuffer.allocate(80).order(ByteOrder.LITTLE_ENDIAN)
            .putInt(1).putInt(1).putInt(1).putInt(1).putInt(2).putFloat(1.9f)
            .putDouble(1).putDouble(.007).putDouble(1)
            .putFloat((i%7)/6f).putFloat((i%11)/10f).putFloat((i%13)/12f).putFloat(.25f)
            .putDouble(0).putDouble(0).array();
    }
    @Test public void seedFreshDenseDocument() {
        Assume.assumeTrue("Explicit -e ipSeedStageB true required",
            "true".equals(InstrumentationRegistry.getArguments().getString("ipSeedStageB")));
        Context ctx=InstrumentationRegistry.getInstrumentation().getTargetContext();
        assertEquals("com.infinipaint.demo.stageb.m03verify",ctx.getPackageName());
        File path=new File(ctx.getNoBackupFilesDir(),"documents-v1.sqlite");
        for(String suffix:new String[]{"","-wal","-shm","-journal"})assertFalse("Existing verification database: stop; do not clear it",new File(path.getPath()+suffix).exists());
        assertFalse("Existing derived files: stop",new File(ctx.getNoBackupFilesDir(),"m04-paged-derived").exists());
        final int dense=40000,total=dense+32;
        try(DocumentDatabase db=DocumentDatabase.open(path,true)) {
            UUID doc=db.createDocument();assertEquals(1L,db.reserve(doc,total));
            db.commit(doc,0,1,total,total,w->{for(int i=1;i<=total;i++) {
                double x=i<=dense?160+(i%211):4300+(i%16)*24.;
                double y=i<=dense?120+(i%137):160+(i%2)*80.;
                byte[] sample=ByteBuffer.allocate(36).order(ByteOrder.LITTLE_ENDIAN)
                    .putDouble(x).putDouble(y).putDouble(1).putFloat(.8f).putFloat(0).putFloat(0).array();
                w.insertAfter(i,i-1,header(i),1,k->{assertEquals(0,k);return sample;});
            }});
            db.select(doc);assertTrue(db.saveView(doc,1,0,0,1));
            Log.i("IP_STAGE_B_DEVICE","seeded disposable document="+doc+" revision=1 dense="+dense+" total="+total+"; start activity only after runner exits");
        }
    }
}
