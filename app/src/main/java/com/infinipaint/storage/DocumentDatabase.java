package com.infinipaint.storage;

import android.database.Cursor;
import android.database.sqlite.SQLiteDatabase;
import android.database.sqlite.SQLiteException;
import android.database.sqlite.SQLiteStatement;

import java.io.Closeable;
import java.io.File;
import java.io.DataInputStream;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.UUID;
import java.util.Objects;
import java.util.concurrent.CancellationException;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.BooleanSupplier;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/**
 * Worker-confined catalog and transaction boundary. The caller supplies an app-private
 * path. Existing DBs are never initialized, upgraded, deleted or retried as new.
 * No references to an Activity, View, renderer or input state.
 */
public final class DocumentDatabase implements Closeable {
    private final SQLiteDatabase db;
    private final Thread owner;
    private SpanReview activeSpanReview;
    // Worker-only diagnostics: full-walk SQL pages, rows, inline records,
    // fallback chunk queries, max retained metadata/raw payload bytes.
    private final long[] spanWalkStats=new long[5];
    // Point selects, exact inline records, fallback chunk queries, peak inline payload.
    private final long[] spanPointStats=new long[4];
    long[] spanPointCounters(){checkThread();return spanPointStats.clone();}
    long[] spanWalkCounters(){checkThread();return spanWalkStats.clone();}
    private final java.util.Set<PagedEditor> pagedEditors=new java.util.HashSet<>();
    static final int FORMAT = 1;
    private static final int APPLICATION_ID = 0x49504443; // "IPDC"
    public static final int CHUNK_BYTES = 65520; // 1820 whole 36-byte samples

    private DocumentDatabase(SQLiteDatabase db) {
        this.db = db;
        owner = Thread.currentThread();
    }

    // Call only on the single app-lifetime storage worker. initialize is explicit.
    public static DocumentDatabase open(File path, boolean initialize) {
        if (initialize == path.exists())
            throw new SQLiteException(initialize ? "Catalog already exists" : "Catalog is missing");
        if (initialize) {
            for (String suffix : new String[]{"-wal", "-shm", "-journal"})
                if (new File(path.getPath() + suffix).exists())
                    throw new SQLiteException("Preserved catalog sidecar requires recovery");
        } else {
            // Do not let SQLite open/recover an unrelated or obviously truncated
            // file (including an existing zero-byte file) as an empty database.
            byte[] magic=new byte[16];
            try(DataInputStream in=new DataInputStream(new FileInputStream(path))) {
                in.readFully(magic);
            } catch(IOException e) {
                throw new SQLiteException("Unreadable catalog; files preserved",e);
            }
            if(!Arrays.equals(magic,"SQLite format 3\0".getBytes(StandardCharsets.US_ASCII)))
                throw new SQLiteException("Not a SQLite catalog; files preserved");
            // Check compatibility before allowing the writable connection to
            // change journal mode or run schema statements on an unknown file.
            SQLiteDatabase.OpenParams probe=new SQLiteDatabase.OpenParams.Builder()
                    .setOpenFlags(SQLiteDatabase.OPEN_READONLY)
                    .setErrorHandler(d->{throw new SQLiteException("Catalog corrupt; files preserved");}).build();
            try(SQLiteDatabase ro=SQLiteDatabase.openDatabase(path,probe)) {verifyFormat(ro);}
        }
        SQLiteDatabase.OpenParams.Builder params = new SQLiteDatabase.OpenParams.Builder()
                .setOpenFlags(SQLiteDatabase.OPEN_READWRITE | SQLiteDatabase.ENABLE_WRITE_AHEAD_LOGGING
                        | (initialize ? SQLiteDatabase.CREATE_IF_NECESSARY : 0))
                .setJournalMode(SQLiteDatabase.JOURNAL_MODE_WAL)
                .setSynchronousMode(SQLiteDatabase.SYNC_MODE_FULL)
                // Never invoke DefaultDatabaseErrorHandler (it deletes database files).
                .setErrorHandler(d -> { throw new SQLiteException("Catalog corrupt; files preserved"); });
        SQLiteDatabase db = SQLiteDatabase.openDatabase(path, params.build());
        try {
            db.setForeignKeyConstraintsEnabled(true);
            db.beginTransactionNonExclusive();
            try {
                // Check on the transaction's writer connection.
                if (!"wal".equalsIgnoreCase(scalar(db, "PRAGMA journal_mode")) ||
                        !"2".equals(scalar(db, "PRAGMA synchronous")) ||
                        !"1".equals(scalar(db, "PRAGMA foreign_keys")))
                    throw new SQLiteException("Required SQLite durability settings unavailable");
                if (initialize) createSchema(db);
                verifyFormat(db);
                db.setTransactionSuccessful();
            } finally {
                db.endTransaction();
            }
            return new DocumentDatabase(db);
        } catch (RuntimeException | Error e) {
            db.close();
            throw e;
        }
    }

    private static String scalar(SQLiteDatabase db, String sql) {
        try (Cursor c = db.rawQuery(sql, null)) {
            if (!c.moveToFirst()) throw new SQLiteException("Missing catalog value");
            return c.getString(0);
        }
    }
    private static void verifyFormat(SQLiteDatabase db) {
        if(db.getVersion()!=FORMAT || !Integer.toString(APPLICATION_ID).equals(scalar(db,"PRAGMA application_id")))
            throw new SQLiteException("Unsupported catalog; migration not performed");
    }

    private static void createSchema(SQLiteDatabase db) {
        db.execSQL("CREATE TABLE document(uuid TEXT PRIMARY KEY NOT NULL, revision INTEGER NOT NULL DEFAULT 0," +
                " ceiling INTEGER NOT NULL DEFAULT 0, head INTEGER NOT NULL DEFAULT 0," +
                " tail INTEGER NOT NULL DEFAULT 0, count INTEGER NOT NULL DEFAULT 0," +
                " last_token TEXT, view_seq INTEGER NOT NULL DEFAULT 0, pan_x REAL NOT NULL DEFAULT 0," +
                " pan_y REAL NOT NULL DEFAULT 0, zoom REAL NOT NULL DEFAULT 1," +
                " CHECK(revision>=0 AND ceiling>=0 AND count>=0 AND head>=0 AND tail>=0))");
        db.execSQL("CREATE TABLE catalog(singleton INTEGER PRIMARY KEY CHECK(singleton=1)," +
                " current TEXT REFERENCES document(uuid))");
        db.execSQL("INSERT INTO catalog VALUES(1,NULL)");
        db.execSQL("CREATE TABLE stroke(doc TEXT NOT NULL REFERENCES document(uuid)," +
                " id INTEGER NOT NULL CHECK(id>0), prev INTEGER NOT NULL CHECK(prev>=0)," +
                " next INTEGER NOT NULL CHECK(next>=0), content_rev INTEGER NOT NULL," +
                " geometry_rev INTEGER NOT NULL, header BLOB NOT NULL CHECK(length(header)<=1024)," +
                " samples INTEGER NOT NULL CHECK(samples BETWEEN 1 AND 1000000)," +
                " digest BLOB NOT NULL CHECK(length(digest)=32), PRIMARY KEY(doc,id)) WITHOUT ROWID");
        db.execSQL("CREATE TABLE chunk(doc TEXT NOT NULL, id INTEGER NOT NULL, ordinal INTEGER NOT NULL" +
                " CHECK(ordinal BETWEEN 0 AND 549), data BLOB NOT NULL CHECK(length(data) BETWEEN 36 AND " +
                CHUNK_BYTES + " AND length(data)%36=0), PRIMARY KEY(doc,id,ordinal)," +
                " FOREIGN KEY(doc,id) REFERENCES stroke(doc,id) ON DELETE CASCADE) WITHOUT ROWID");
        db.execSQL("PRAGMA application_id=" + APPLICATION_ID);
        db.setVersion(FORMAT);
    }
    /** Diagnostic evidence from this connection. A FULL checkpoint is explicit,
     * never triggered on input or as part of every autosave. */
    long[] checkpointStats() {
        checkThread();
        try(Cursor c=db.rawQuery("PRAGMA wal_checkpoint(FULL)",null)) {
            if(!c.moveToFirst()) throw new SQLiteException("No checkpoint statistics");
            return new long[]{c.getLong(0),c.getLong(1),c.getLong(2),
                    Long.parseLong(scalar(db,"PRAGMA page_size")),Long.parseLong(scalar(db,"PRAGMA cache_size"))};
        }
    }

    private void checkThread() {
        if (Thread.currentThread()!=owner) throw new IllegalStateException("Not storage worker");
        if (db.inTransaction()) throw new IllegalStateException("Reentrant catalog operation");
    }

    public UUID createDocument() {
        checkThread();
        // INSERT OR IGNORE applies here only to the UUID uniqueness constraint.
        try (SQLiteStatement s = db.compileStatement("INSERT OR IGNORE INTO document(uuid) VALUES(?)")) {
            for (int i=0;i<8;i++) {
                UUID id=UUID.randomUUID();
                s.bindString(1,id.toString());
                if (s.executeInsert()!=-1) return id;
            }
        }
        throw new SQLiteException("Could not allocate a unique document identity");
    }

    /** Returns inclusive start; commit of this reservation precedes use of any ID. */
    public long reserve(UUID id, int number) {
        checkThread();
        if (number<=0) throw new IllegalArgumentException("Invalid reservation");
        String key=id.toString();
        db.beginTransactionNonExclusive();
        try (Cursor c=db.rawQuery("SELECT ceiling FROM document WHERE uuid=?", new String[]{key})) {
            if (!c.moveToFirst()) throw new SQLiteException("Unknown document");
            long end=c.getLong(0);
            if(end<0 || end>Long.MAX_VALUE-number) throw new SQLiteException("Stroke ID range exhausted");
            db.execSQL("UPDATE document SET ceiling=? WHERE uuid=?", new Object[]{end+number,key});
            db.setTransactionSuccessful();
            return end+1;
        } finally { db.endTransaction(); }
    }

    /** Called after successful validation/load, never as part of probing a candidate. */
    public void select(UUID id) {
        checkThread();
        db.execSQL("UPDATE catalog SET current=? WHERE singleton=1",new Object[]{id.toString()});
    }

    public UUID selected() {
        checkThread();
        String s=scalar(db,"SELECT current FROM catalog WHERE singleton=1");
        return s==null?null:UUID.fromString(s);
    }
    public UUID next(UUID after) {
        checkThread();
        String key=after==null?"":after.toString();
        try(Cursor c=db.rawQuery("SELECT uuid FROM document WHERE uuid>? ORDER BY uuid LIMIT 1",new String[]{key})) {
            if(c.moveToFirst()) return UUID.fromString(c.getString(0));
        }
        try(Cursor c=db.rawQuery("SELECT uuid FROM document ORDER BY uuid LIMIT 1",null)) {
            return c.moveToFirst()?UUID.fromString(c.getString(0)):null;
        }
    }

    public static final class View {
        public final long seq;
        public final double x,y,zoom;
        private View(Cursor c) {
            seq=c.getLong(0); x=c.getDouble(1); y=c.getDouble(2); zoom=c.getDouble(3);
            if (seq<0 || !Double.isFinite(x) || !Double.isFinite(y) || !(zoom>=.1 && zoom<=16))
                throw new SQLiteException("Invalid stored camera");
        }
    }
    public View view(UUID id) {
        checkThread();
        try (Cursor c=db.rawQuery("SELECT view_seq,pan_x,pan_y,zoom FROM document WHERE uuid=?",
                new String[]{id.toString()})) {
            if (!c.moveToFirst()) throw new SQLiteException("Unknown document");
            return new View(c);
        }
    }

    /** Streaming boundary: a source supplies only the requested chunk; returned arrays
     * are consumed before requesting another one. Native codec validates every value. */
    public interface ChunkSource { byte[] read(int ordinal); }
    public interface Changes { void write(Writer writer); }
    private interface SpanEditHook {void touch(long id,boolean geometry);void clear();}
    public static final class Writer {
        private SQLiteDatabase transaction;
        private final String key;
        private final long revision;
        private final SpanEditHook spanEdit;
        private long head,tail,count,ceiling;
        private boolean failed;
        private Writer(SQLiteDatabase tx,String key,long revision,long head,long tail,long count,long ceiling,SpanEditHook spanEdit) {
            transaction=tx; this.key=key; this.revision=revision;
            this.head=head; this.tail=tail; this.count=count; this.ceiling=ceiling;this.spanEdit=spanEdit;
        }
        private SQLiteDatabase tx() {
            if (transaction==null || !transaction.inTransaction() || failed)
                throw new IllegalStateException("Writer used outside its transaction");
            return transaction;
        }
        private void touch(long id,boolean geometry) {if(id!=0&&spanEdit!=null)spanEdit.touch(id,geometry);}
        public void remove(long id) {
            SQLiteDatabase db=tx();
            failed=true;
            long[] links=links(db,id);
            touch(id,true);touch(links[0],false);touch(links[1],false);
            if(db.delete("stroke","doc=? AND id=?",new String[]{key,Long.toString(id)})!=1)
                throw new SQLiteException("Missing stroke");
            if(links[0]==0) head=links[1]; else setLink(db,links[0],true,links[1]);
            if(links[1]==0) tail=links[0]; else setLink(db,links[1],false,links[0]);
            --count;
            failed=false;
        }
        public void removeIfPresent(long id) {
            SQLiteDatabase db=tx();
            try(Cursor c=db.rawQuery("SELECT 1 FROM stroke WHERE doc=? AND id=?",new String[]{key,Long.toString(id)})) {
                if(c.moveToFirst()) remove(id);
            }
        }
        public void insertAfter(long id,long prev,byte[] header,int count,ChunkSource source) {
            insert(id,prev,prev==0?head:links(tx(),prev)[1],header,count,source);
        }
        void restoreGeometryRevision(long id,long geometry) {
            if(geometry<=0 || geometry>revision) throw new SQLiteException("Invalid geometry revision");
            if(geometry!=revision) {SQLiteDatabase db=tx();touch(id,true);db.execSQL("UPDATE stroke SET geometry_rev=? WHERE doc=? AND id=?",
                    new Object[]{geometry,key,id});}
        }
        public void clear() {
            SQLiteDatabase db=tx(); failed=true;
            if(spanEdit!=null)spanEdit.clear();
            db.delete("stroke","doc=?",new String[]{key});
            head=tail=count=0; failed=false;
        }
        private long[] links(SQLiteDatabase db,long id) {
            try(Cursor c=db.rawQuery("SELECT prev,next FROM stroke WHERE doc=? AND id=?",
                    new String[]{key,Long.toString(id)})) {
                if(!c.moveToFirst()) throw new SQLiteException("Missing order neighbor");
                return new long[]{c.getLong(0),c.getLong(1)};
            }
        }
        private void setLink(SQLiteDatabase db,long id,boolean forward,long value) {
            try (SQLiteStatement s=db.compileStatement("UPDATE stroke SET "+(forward?"next":"prev")+"=? WHERE doc=? AND id=?")) {
                s.bindLong(1,value); s.bindString(2,key); s.bindLong(3,id);
                if(s.executeUpdateDelete()!=1) throw new SQLiteException("Missing stroke to relink");
            }
        }
        public void insert(long id,long prev,long next,byte[] header,int count,ChunkSource source) {
            SQLiteDatabase db=tx(); failed=true;
            if(header.length!=80 || count<=0 || count>1000000 || id<=0 || id>ceiling)
                throw new IllegalArgumentException("Invalid record");
            if((prev==0?head:links(db,prev)[1])!=next || (next==0?tail:links(db,next)[0])!=prev)
                throw new SQLiteException("Invalid insertion slot");
            touch(id,true);touch(prev,false);touch(next,false);
            MessageDigest hash=sha();
            hash.update(header);
            db.execSQL("INSERT INTO stroke VALUES(?,?,?,?,?,?,?,?,zeroblob(32))",
                    new Object[]{key,id,prev,next,revision,revision,header,count});
            try(SQLiteStatement s=db.compileStatement("INSERT INTO chunk VALUES(?,?,?,?)")) {
                s.bindString(1,key); s.bindLong(2,id);
                int remaining=count*36;
                for(int i=0;remaining>0;i++) {
                    byte[] b=source.read(i);
                    if(b.length!=Math.min(remaining,CHUNK_BYTES)) throw new IllegalArgumentException("Invalid chunk size");
                    s.bindLong(3,i); s.bindBlob(4,b); s.executeInsert();
                    hash.update(b); remaining-=b.length;
                }
            }
            db.execSQL("UPDATE stroke SET digest=? WHERE doc=? AND id=?",new Object[]{hash.digest(),key,id});
            if(prev==0) head=id; else setLink(db,prev,true,id);
            if(next==0) tail=id; else setLink(db,next,false,id);
            this.count++; failed=false;
        }
    }

    private static MessageDigest sha() {
        try { return MessageDigest.getInstance("SHA-256"); }
        catch(NoSuchAlgorithmException e) { throw new AssertionError(e); }
    }

    /** Returns only after complete group commit. A thrown exception never authorizes a durable ack. */
    public void commit(UUID id,long base,long head,long tail,long count,Changes changes) {
        commit(id,UUID.randomUUID(),base,head,tail,count,changes);
    }
    public void commit(UUID id,UUID token,long base,long head,long tail,long count,Changes changes) {
        checkThread();
        if(base<0 || base==Long.MAX_VALUE || count<0 ||
                (count==0 ? head!=0 || tail!=0 : head<=0 || tail<=0))
            throw new IllegalArgumentException("Invalid document change");
        String key=id.toString();
        db.beginTransactionNonExclusive();
        Writer w=null;SpanEdit edit=null;boolean successful=false;
        try(Cursor c=db.rawQuery("SELECT head,tail,count,ceiling,revision,last_token FROM document WHERE uuid=?",new String[]{key});
            SQLiteStatement s=db.compileStatement("UPDATE document SET revision=?,head=?,tail=?,count=?,last_token=?" +
                " WHERE uuid=? AND revision=? AND ceiling>=?")) {
            if(!c.moveToFirst()) throw new SQLiteException("Missing document");
            if(c.getLong(4)==base+1 && token.toString().equals(c.getString(5))) {
                db.setTransactionSuccessful(); return;
            }
            if(activeSpanReview!=null&&activeSpanReview.doc.equals(id)&&c.getLong(4)==base) {
                SpanRoot old=new SpanRoot(base,c.getLong(3),c.getLong(0),c.getLong(1),c.getLong(2));
                if(activeSpanReview.root.sameGeneration(old))edit=activeSpanReview.beginLocalEdit(old);
            }
            w=new Writer(db,key,base+1,c.getLong(0),c.getLong(1),c.getLong(2),c.getLong(3),edit);
            s.bindLong(1,base+1); s.bindLong(2,head); s.bindLong(3,tail); s.bindLong(4,count);
            s.bindString(5,token.toString()); s.bindString(6,key); s.bindLong(7,base); s.bindLong(8,Math.max(head,tail));
            if(s.executeUpdateDelete()!=1) throw new SQLiteException("Document revision/identity conflict");
            changes.write(w);
            if(w.failed || w.head!=head || w.tail!=tail || w.count!=count)
                throw new SQLiteException("Incomplete document change");
            db.setTransactionSuccessful();successful=true;
        } finally {
            if(w!=null) w.transaction=null;
            try {db.endTransaction();}
            catch(RuntimeException|Error failure){successful=false;throw failure;}
            finally {if(edit!=null&&!successful)edit.abort();}
        }
        // Derived publication is strictly AFTER authoritative SQL durability.
        // Failure is not a failed canonical commit or a reason to repeat it.
        if(edit!=null)edit.publish();
        else if(activeSpanReview!=null&&activeSpanReview.doc.equals(id))activeSpanReview.invalidate();
    }

    /** Consumer builds an isolated candidate, never the current document. Discard it
     * on ANY exception, including a digest mismatch after the final chunk. */
    public interface RecordSink {
        void stroke(long id,long prev,long next,long content,long geometry,int samples,byte[] header);
        void chunk(byte[] bytes);
        void endStroke();
    }
    public interface Restore extends RecordSink {
        void begin(UUID id,long revision,long ceiling,long count);
    }
    // Cumulative process counters. Full-load successes mean a verified record,
    // not that the entire document was subsequently activated.
    private static final AtomicLong[] READS = new AtomicLong[12];
    static {for(int i=0;i<READS.length;i++) READS[i]=new AtomicLong();}
    public static long[] canonicalReadCounters() {
        long[] values=new long[READS.length];
        for(int i=0;i<values.length;i++) values[i]=READS[i].get();
        return values;
    }
    private static void checkCancelled(BooleanSupplier cancelled) {
        if(cancelled.getAsBoolean()) throw new CancellationException("Obsolete canonical request");
    }
    private static final class RecordRead {
        final long prev,next,bytes;
        RecordRead(long prev,long next,long bytes) {this.prev=prev;this.next=next;this.bytes=bytes;}
    }
    private RecordRead streamRecord(String key,long record,long previous,long rev,long ceiling,
            long expectedContent,long expectedGeometry,long maxSampleBytes,
            BooleanSupplier cancelled,RecordSink into) {
        if(record<=0 || record>ceiling) throw new SQLiteException("Invalid linked identity");
        String[] args={key,Long.toString(record)};
        checkCancelled(cancelled);
        READS[0].incrementAndGet();
        try(Cursor c=db.rawQuery("SELECT prev,next,content_rev,geometry_rev,samples,length(header)," +
                "substr(header,1,80),length(digest),substr(digest,1,32) FROM stroke WHERE doc=? AND id=?",args)) {
            if(!c.moveToFirst() || (previous>=0 && c.getLong(0)!=previous))
                throw new SQLiteException("Broken order chain");
            long prev=c.getLong(0),next=c.getLong(1),content=c.getLong(2),geometry=c.getLong(3),n=c.getLong(4);
            if(prev<0 || prev>ceiling || next<0 || next>ceiling || prev==record || next==record ||
                    content<=0 || content>rev || geometry<=0 || geometry>content || n<=0 ||
                    n>1000000 || n*36>maxSampleBytes || c.getLong(5)!=80 || c.getLong(7)!=32)
                throw new SQLiteException("Invalid stroke header or load budget");
            if(expectedContent>0 && (content!=expectedContent || geometry!=expectedGeometry)) {
                READS[8].incrementAndGet();throw new SQLiteException("Stale stroke revisions");
            }
            byte[] header=c.getBlob(6),digest=c.getBlob(8);
            if(header.length!=80 || digest.length!=32) throw new SQLiteException("Malformed header blob");
            MessageDigest hash=sha();hash.update(header);
            into.stroke(record,prev,next,content,geometry,(int)n,header);
            long remaining=n*36;
            try(Cursor chunks=db.rawQuery("SELECT ordinal,length(data),substr(data,1,"+CHUNK_BYTES+
                    ") FROM chunk WHERE doc=? AND id=? ORDER BY ordinal",args)) {
                int ordinal=0;
                while(chunks.moveToNext()) {
                    checkCancelled(cancelled);
                    if(remaining==0 || chunks.getLong(0)!=ordinal++ ||
                            chunks.getLong(1)!=Math.min(remaining,CHUNK_BYTES))
                        throw new SQLiteException("Malformed sample chunk");
                    byte[] data=chunks.getBlob(2);
                    if(data.length!=Math.min(remaining,CHUNK_BYTES)) throw new SQLiteException("Malformed sample blob");
                    hash.update(data);READS[2].incrementAndGet();READS[3].addAndGet(data.length);
                    into.chunk(data);remaining-=data.length;
                }
            }
            if(remaining!=0 || !MessageDigest.isEqual(hash.digest(),digest)) {
                READS[7].incrementAndGet();throw new SQLiteException("Stroke checksum or size mismatch");
            }
            checkCancelled(cancelled);into.endStroke();READS[1].incrementAndGet();
            return new RecordRead(prev,next,n*36);
        }
    }
    public void load(UUID id,long maxRecords,long maxSampleBytes,Restore into) {
        checkThread();
        String key=id.toString();
        db.beginTransactionNonExclusive(); // single writer, coherent snapshot
        try(Cursor meta=db.rawQuery("SELECT revision,ceiling,head,tail,count FROM document WHERE uuid=?",
                new String[]{key})) {
            if(!meta.moveToFirst()) throw new SQLiteException("Unknown document");
            long rev=meta.getLong(0), ceiling=meta.getLong(1), head=meta.getLong(2);
            long tail=meta.getLong(3), count=meta.getLong(4);
            if(rev<0 || ceiling<0 || count<0 || count>maxRecords || maxSampleBytes<0 ||
                    (count==0 ? head!=0 || tail!=0 : head<=0 || tail<=0))
                throw new SQLiteException("Invalid or oversized document");
            try(Cursor totals=db.rawQuery("SELECT count(*) FROM stroke WHERE doc=?",new String[]{key})) {
                if(!totals.moveToFirst() || totals.getLong(0)!=count) throw new SQLiteException("Unlinked records");
            }
            into.begin(id,rev,ceiling,count);
            long record=head,previous=0;
            // Complete validation remains mandatory before document selection.
            for(long i=0;i<count;i++) {
                RecordRead read=streamRecord(key,record,previous,rev,ceiling,0,0,maxSampleBytes,()->false,into);
                maxSampleBytes-=read.bytes;previous=record;record=read.next;
            }
            if(record!=0 || previous!=tail) throw new SQLiteException("Invalid document tail");
            db.setTransactionSuccessful();
        } finally { db.endTransaction(); }
    }
    /** Targeted read of a single canonical record under an exact durable revision.
     * Does NOT validate the entire document/order root. The caller must already
     * have validated that root and must discard the sink on ANY failure. Pending
     * visible edits are not part of this durable snapshot. */
    void readStroke(UUID doc,long revision,long id,long content,long geometry,long maxSampleBytes,
                    BooleanSupplier cancelled,RecordSink into) {
        checkThread();Objects.requireNonNull(doc);Objects.requireNonNull(cancelled);Objects.requireNonNull(into);
        if(revision<=0||id<=0||content<=0||content>revision||geometry<=0||geometry>content||maxSampleBytes<36)
            throw new IllegalArgumentException("Invalid canonical read request");
        READS[4].incrementAndGet();long start=System.nanoTime();
        try {
            checkCancelled(cancelled);
            String key=doc.toString();
            db.beginTransactionNonExclusive();
            try(Cursor meta=db.rawQuery("SELECT revision,ceiling,head,tail,count FROM document WHERE uuid=?",new String[]{key})) {
                if(!meta.moveToFirst()||meta.getLong(0)!=revision) {
                    READS[8].incrementAndGet();throw new SQLiteException("Stale document revision");
                }
                long ceiling=meta.getLong(1),head=meta.getLong(2),tail=meta.getLong(3);
                if(ceiling<id||head<=0||head>ceiling||tail<=0||tail>ceiling||meta.getLong(4)<=0)
                    throw new SQLiteException("Invalid document root");
                RecordRead read=streamRecord(key,id,-1,revision,ceiling,content,geometry,maxSampleBytes,cancelled,into);
                // A targeted read also checks its immediate reciprocal links.
                // Complete chain validation remains the responsibility of load.
                if((read.prev==0)!=(head==id)||(read.next==0)!=(tail==id)||
                        (read.prev!=0&&!linked(key,read.prev,"next",id))||
                        (read.next!=0&&!linked(key,read.next,"prev",id)))
                    throw new SQLiteException("Invalid canonical order neighbor");
                checkCancelled(cancelled);db.setTransactionSuccessful();
            } finally {db.endTransaction();}
            checkCancelled(cancelled);READS[5].incrementAndGet();
        } catch(CancellationException e) {READS[9].incrementAndGet();throw e;}
          catch(RuntimeException | Error e) {READS[6].incrementAndGet();throw e;}
        finally {long ns=System.nanoTime()-start;READS[10].addAndGet(ns);READS[11].accumulateAndGet(ns,Math::max);}
    }

    private boolean linked(String doc,long id,String column,long expected) {
        try(Cursor c=db.rawQuery("SELECT "+column+" FROM stroke WHERE doc=? AND id=?",
                new String[]{doc,Long.toString(id)})) {return c.moveToFirst()&&c.getLong(0)==expected;}
    }
    public static long[] canonicalRangeCounters() {return StorePort.rangeCounters();}
    /** One verified, bounded spline-interval page. The exact revision and
     * geometry identity travel with the data. Consumers must revalidate the
     * desired scene before publishing it. No pending/unsaved edits are read.
     * The final packet of a stroke is its terminal connector/dab. */
    static final class CurveRange {
        final UUID doc;
        final long revision,id,content,geometry;
        private final byte[] data;
        CurveRange(UUID doc,long revision,long id,long content,long geometry,byte[] data) {
            this.doc=doc;this.revision=revision;this.id=id;this.content=content;this.geometry=geometry;
            this.data=Objects.requireNonNull(data);
        }
        java.nio.ByteBuffer packet() {
            return java.nio.ByteBuffer.wrap(data).asReadOnlyBuffer().order(java.nio.ByteOrder.LITTLE_ENDIAN);
        }
    }
    /** Requested interval ordinals are independent of input chunk boundaries.
     * The v1 filter is stateful, so this implementation replays the requested
     * stroke from its beginning, never the entire document. No persistent
     * checkpoints or page-addressed coefficient cache yet. */
    CurveRange readCurveRange(UUID doc,long revision,long id,long content,long geometry,
                              int first,int count,long maxSampleBytes,BooleanSupplier cancelled) {
        checkThread();
        if(first<0||first>1000000||count<=0||count>128||(long)first+count>1000001)
            throw new IllegalArgumentException("Invalid curve range");
        final long[] token={0};final byte[][] packet={null};
        try {
            readStroke(doc,revision,id,content,geometry,maxSampleBytes,cancelled,new RecordSink() {
                public void stroke(long i,long prev,long next,long cr,long gr,int samples,byte[] header) {
                    token[0]=StorePort.rangeBegin(header,samples,first,count);
                    if(token[0]<=0) throw new IllegalStateException("Curve range admission failed");
                }
                public void chunk(byte[] bytes) {
                    // Check for obsolete intent between bounded decode slices;
                    // no additional Java chunk copy and no time-limit claim.
                    final int slice=64*36;
                    for(int offset=0;offset<bytes.length;offset+=slice) {
                        checkCancelled(cancelled);
                        StorePort.rangeChunk(token[0],bytes,offset,Math.min(slice,bytes.length-offset));
                    }
                }
                public void endStroke() {packet[0]=Objects.requireNonNull(StorePort.rangeFinish(token[0]));}
            });
            return new CurveRange(doc,revision,id,content,geometry,packet[0]);
        } finally {if(token[0]!=0) StorePort.rangeDiscard(token[0]);}
    }

    // Review-only storage-to-span path. This uses the actual v1 tables and
    // worker-owned transactions; EditorStore must not activate it until the
    // paged editing and renderer publication lifecycle is integrated.
    private static final class SpanRoot {
        final long revision,ceiling,head,tail,count;
        SpanRoot(Cursor c) {this(c.getLong(0),c.getLong(1),c.getLong(2),c.getLong(3),c.getLong(4));}
        SpanRoot(long revision,long ceiling,long head,long tail,long count) {this.revision=revision;this.ceiling=ceiling;this.head=head;this.tail=tail;this.count=count;}
        boolean sameGeneration(SpanRoot other) {
            return revision==other.revision&&head==other.head&&tail==other.tail&&count==other.count&&ceiling<=other.ceiling;
        }
    }
    private SpanRoot spanRoot(String key) {
        try(Cursor c=db.rawQuery("SELECT revision,ceiling,head,tail,count FROM document WHERE uuid=?",new String[]{key})) {
            if(!c.moveToFirst()) throw new SQLiteException("Unknown document");
            SpanRoot root=new SpanRoot(c);
            if(root.revision<0||root.ceiling<0||root.count<0||root.count>root.ceiling||
                    (root.count==0?(root.head!=0||root.tail!=0):(root.head<=0||root.tail<=0||root.head>root.ceiling||root.tail>root.ceiling)))
                throw new SQLiteException("Invalid span document root");
            return root;
        }
    }
    private final class SpanSource implements SpanPort.Source {
        final String key;final SpanRoot root;final BooleanSupplier stop;final boolean validateNeighbors;boolean metadataWalkOnly;
        // Bounded linked-order read-ahead for canonical walks only. Short
        // single-chunk records carry bytes in the same pinned SQL query.
        private static final int WALK_ROWS=128,WALK_RAW_BYTES=128*36;
        private final byte[][] walkMeta=new byte[WALK_ROWS][],walkRaw=new byte[WALK_ROWS][];
        private int walkPos,walkCount;
        private byte[] selectedRaw;
        private boolean selectedFromWalk;
        long next,selected;
        SpanSource(String key,SpanRoot root,BooleanSupplier stop) {this(key,root,stop,true);}
        SpanSource(String key,SpanRoot root,BooleanSupplier stop,boolean validateNeighbors) {this.key=key;this.root=root;this.stop=stop;this.validateNeighbors=validateNeighbors;rewind();}
        private void inside() {
            if(Thread.currentThread()!=owner||!db.inTransaction()) throw new IllegalStateException("Span source outside worker snapshot");
        }
        public boolean cancelled() {return stop.getAsBoolean();}
        private void clearWalk(){java.util.Arrays.fill(walkMeta,null);java.util.Arrays.fill(walkRaw,null);walkPos=walkCount=0;selectedRaw=null;selectedFromWalk=false;}
        public void rewind() {inside();clearWalk();next=root.head;selected=0;}
        private void fillWalk() {
            clearWalk();
            // Follow actual paint order, not numeric IDs. A corrupt cycle
            // cannot recurse indefinitely; native verifies predecessor/tail.
            String sql="WITH RECURSIVE walk(id,depth) AS (SELECT CAST(? AS INTEGER),0 UNION ALL "+
                    "SELECT s.next,w.depth+1 FROM walk w CROSS JOIN stroke s ON s.doc=? AND s.id=w.id "+
                    "WHERE w.depth<"+(WALK_ROWS-1)+" AND s.next>0) "+
                    "SELECT s.id,s.prev,s.next,s.content_rev,s.geometry_rev,s.samples,length(s.header),"+
                    "substr(s.header,1,80),length(s.digest),substr(s.digest,1,32),"+
                    (metadataWalkOnly?"NULL":"CASE WHEN length(c.data)=s.samples*36 AND length(c.data)<="+WALK_RAW_BYTES+
                    " AND NOT EXISTS(SELECT 1 FROM chunk extra WHERE extra.doc=s.doc AND extra.id=s.id AND extra.ordinal<>0) "+
                    "THEN c.data ELSE NULL END")+" FROM walk w CROSS JOIN stroke s ON s.doc=? AND s.id=w.id "+
                    (metadataWalkOnly?"":"LEFT JOIN chunk c ON c.doc=s.doc AND c.id=s.id AND c.ordinal=0 ")+"ORDER BY w.depth";
            long pageBytes=0;spanWalkStats[0]++;
            try(Cursor c=db.rawQuery(sql,new String[]{Long.toString(next),key,key})) {
                if(c.moveToFirst()) do {
                    checkCancelled(stop);
                    if(walkCount==WALK_ROWS) throw new SQLiteException("Span walk page overflow");
                    long id=c.getLong(0),prev=c.getLong(1),following=c.getLong(2),content=c.getLong(3),geometry=c.getLong(4),samples=c.getLong(5);
                    walkMeta[walkCount]=encodeMetadata(id,prev,following,content,geometry,samples,c.getLong(6),c.getBlob(7),c.getLong(8),c.getBlob(9));
                    byte[] raw=c.getBlob(10);
                    if(raw!=null&&(raw.length!=samples*36||raw.length>WALK_RAW_BYTES)) throw new SQLiteException("Invalid cached canonical bytes");
                    walkRaw[walkCount++]=raw;
                    pageBytes+=156+(raw==null?0:raw.length);spanWalkStats[1]++;
                    if(raw!=null)spanWalkStats[2]++;
                    spanWalkStats[4]=Math.max(spanWalkStats[4],pageBytes);
                } while(c.moveToNext());
            }
            if(walkCount==0) throw new SQLiteException("Missing span source");
        }
        public byte[] nextMetadata() {
            inside();selectedRaw=null;if(next==0)return null;
            if(walkPos==walkCount)fillWalk();
            byte[] bytes=walkMeta[walkPos];
            java.nio.ByteBuffer b=java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN);
            if(b.getLong(0)!=next)throw new SQLiteException("Broken linked span walk");
            selected=next;next=b.getLong(16);selectedRaw=walkRaw[walkPos];selectedFromWalk=true;
            walkMeta[walkPos]=null;walkRaw[walkPos++]=null;
            return bytes;
        }
        public byte[] selectMetadata(long id) {inside();selectedRaw=null;selectedFromWalk=false;return metadata(id,false);}
        private byte[] encodeMetadata(long id,long prev,long following,long content,long geometry,long samples,long headerLength,byte[] header,long digestLength,byte[] digest) {
            if(id<=0||id>root.ceiling||prev<0||prev>root.ceiling||following<0||following>root.ceiling||prev==id||following==id||
                    geometry<=0||content<geometry||content>root.revision||samples<=0||samples>1000000||headerLength!=80||digestLength!=32||
                    header==null||digest==null||header.length!=80||digest.length!=32)
                throw new SQLiteException("Invalid span source metadata");
            return java.nio.ByteBuffer.allocate(156).order(java.nio.ByteOrder.LITTLE_ENDIAN)
                    .putLong(id).putLong(prev).putLong(following).putLong(content).putLong(geometry).putInt((int)samples)
                    .put(header).put(digest).array();
        }
        private byte[] metadata(long id,boolean sequential) {
            if(id<=0||id>root.ceiling) throw new SQLiteException("Invalid span identity");
            // One indexed point query in the same pinned snapshot proves both
            // neighbor links and a possible short exact single-chunk payload.
            // A missing/extra/oversized chunk takes the original strict seek
            // path, where EOF and every ordinal are still checked by native.
            String sql="SELECT s.prev,s.next,s.content_rev,s.geometry_rev,s.samples,length(s.header),"+
                    "substr(s.header,1,80),length(s.digest),substr(s.digest,1,32),"+
                    "(s.prev=0 OR EXISTS(SELECT 1 FROM stroke p WHERE p.doc=s.doc AND p.id=s.prev AND p.next=s.id)),"+
                    "(s.next=0 OR EXISTS(SELECT 1 FROM stroke n WHERE n.doc=s.doc AND n.id=s.next AND n.prev=s.id)),"+
                    (metadataWalkOnly?"NULL":"CASE WHEN length(c.data)=s.samples*36 AND length(c.data)<="+WALK_RAW_BYTES+
                    " AND NOT EXISTS(SELECT 1 FROM chunk extra WHERE extra.doc=s.doc AND extra.id=s.id AND extra.ordinal<>0) "+
                    "THEN c.data ELSE NULL END")+" FROM stroke s "+
                    (metadataWalkOnly?"":"LEFT JOIN chunk c ON c.doc=s.doc AND c.id=s.id AND c.ordinal=0 ")+"WHERE s.doc=? AND s.id=?";
            spanPointStats[0]++;
            try(Cursor c=db.rawQuery(sql,new String[]{key,Long.toString(id)})) {
                if(!c.moveToFirst()) {selected=0;if(!sequential)return null;throw new SQLiteException("Missing span source");}
                long prev=c.getLong(0),following=c.getLong(1),content=c.getLong(2),geometry=c.getLong(3),samples=c.getLong(4);
                byte[] bytes=encodeMetadata(id,prev,following,content,geometry,samples,c.getLong(5),c.getBlob(6),c.getLong(7),c.getBlob(8));
                if(validateNeighbors&&!sequential&&((prev==0)!=(root.head==id)||(following==0)!=(root.tail==id)||c.getLong(9)!=1||c.getLong(10)!=1))
                    throw new SQLiteException("Invalid span source neighbors");
                byte[] raw=c.getBlob(11);
                if(raw!=null){
                    if(raw.length!=samples*36||raw.length>WALK_RAW_BYTES)throw new SQLiteException("Invalid cached canonical point bytes");
                    selectedRaw=raw;spanPointStats[1]++;spanPointStats[3]=Math.max(spanPointStats[3],raw.length);
                }
                selected=id;if(sequential) next=following;
                return bytes;
            }
        }
        public byte[] chunk(int ordinal) {
            inside();if(selected<=0||ordinal<0||ordinal>550) throw new IllegalStateException("Invalid span chunk request");
            // Same pinned SQL query proved exactly ordinal zero. Native
            // still hashes and validates every byte, including EOF.
            if(selectedRaw!=null)return ordinal==0?selectedRaw:null;
            if(selectedFromWalk)spanWalkStats[3]++;else spanPointStats[2]++;
            // Seek to the next ordinal, not an equality-only lookup: a gap or
            // an unexpected chunk after the declared EOF must not be hidden.
            try(Cursor c=db.rawQuery("SELECT ordinal,length(data),substr(data,1,"+CHUNK_BYTES+
                    ") FROM chunk WHERE doc=? AND id=? AND ordinal>=? ORDER BY ordinal LIMIT 1",
                    new String[]{key,Long.toString(selected),Integer.toString(ordinal)})) {
                if(!c.moveToFirst()) return null;
                long bytes=c.getLong(1);
                if(c.getLong(0)!=ordinal||bytes<36||bytes>CHUNK_BYTES||bytes%36!=0) throw new SQLiteException("Invalid span source chunk");
                byte[] data=c.getBlob(2);if(data.length!=bytes) throw new SQLiteException("Invalid span source chunk bytes");return data;
            }
        }
    }
    /** Immutable, bounded packet batch; the consumer must match all intent
     * epochs before publication and group all packets of each stroke into one
     * coverage operation. No prefix is returned on failure or cancellation. */
    static final class SpanBatch {
        final UUID doc;final long revision,sceneEpoch,cameraEpoch,contextEpoch;
        private final byte[] bytes;
        final double minX,minY,maxX,maxY;
        SpanBatch(UUID doc,long revision,long scene,long camera,long context,double minX,double minY,double maxX,double maxY,byte[] bytes) {
            this.doc=doc;this.revision=revision;sceneEpoch=scene;cameraEpoch=camera;contextEpoch=context;this.bytes=Objects.requireNonNull(bytes);
            this.minX=minX;this.minY=minY;this.maxX=maxX;this.maxY=maxY;
        }
        boolean matches(UUID doc,long revision,long scene,long camera,long context) {
            return this.doc.equals(doc)&&this.revision==revision&&sceneEpoch==scene&&cameraEpoch==camera&&contextEpoch==context;
        }
        java.nio.ByteBuffer packets() {return java.nio.ByteBuffer.wrap(bytes).asReadOnlyBuffer().order(java.nio.ByteOrder.LITTLE_ENDIAN);}
    }
    /** Worker-confined derived maintenance: capture before each Writer row
     * mutation while the old canonical chunks are readable; publish after SQL
     * commit, never before. This is exercised only with a review lease active.
     * Overflow, Clear or a derived fault leaves the authoritative DB valid and
     * the old review generation stale (queries reject until close/reopen). */
    private final class SpanEdit implements SpanEditHook {
        final SpanReview review;final SpanRoot before;final SpanSource oldSource;
        boolean active=true;
        SpanEdit(SpanReview review,SpanRoot before) {this.review=review;this.before=before;
            oldSource=new SpanSource(review.doc.toString(),before,()->false,false);}
        public void touch(long id,boolean geometry) {
            if(!active)return;
            try {SpanPort.captureEdit(review.token,id,geometry,oldSource);}
            catch(RuntimeException|OutOfMemoryError failure){abort();}
        }
        public void clear(){abort();} // no local compaction for unbounded Clear
        void abort(){if(active){active=false;try{SpanPort.abortEdit(review.token);}catch(RuntimeException|OutOfMemoryError ignored){/* stale review remains unavailable */}}}
        void publish(){
            if(!active){review.invalidate();return;}
            SpanRoot after;
            try {
                db.beginTransactionNonExclusive();
                try {
                    after=spanRoot(review.doc.toString());
                    if(after.revision!=before.revision+1)throw new SQLiteException("Obsolete derived edit");
                    SpanPort.publishEdit(review.token,review.doc.getMostSignificantBits(),review.doc.getLeastSignificantBits(),
                            after.revision,after.ceiling,after.head,after.tail,after.count,new SpanSource(review.doc.toString(),after,()->false));
                    db.setTransactionSuccessful();
                } finally {db.endTransaction();}
                review.root=after;active=false;
            }catch(RuntimeException|OutOfMemoryError failure){abort();review.invalidate();}
        }
    }
    final class SpanReview implements AutoCloseable {
        final UUID doc;private SpanRoot root;private long token;private boolean stale;
        private void invalidate(){if(!stale){stale=true;try{SpanPort.invalidate(token);}catch(RuntimeException|OutOfMemoryError ignored){/* Java lease is stale regardless */}}}
        private SpanReview(UUID doc,SpanRoot root,long token) {this.doc=doc;this.root=root;this.token=token;}
        private SpanEdit beginLocalEdit(SpanRoot before) {
            if(token==0||stale)return null;
            try {SpanEdit edit=new SpanEdit(this,before);SpanPort.startEdit(token);return edit;}
            catch(RuntimeException|OutOfMemoryError failure){return null;}
        }
        // Future renderer reads only needed vector packets. Neither method admits
        // GPU work or claims completeness of a consumer-selected subset.
        byte[] vectorPlan(double x0,double y0,double x1,double y1,int credit,BooleanSupplier cancelled) {
            return vectorAccess(null,x0,y0,x1,y1,credit,cancelled);
        }
        byte[] vectorRead(byte[] plan,BooleanSupplier cancelled) {
            return vectorAccess(Objects.requireNonNull(plan),0,0,0,0,0,cancelled);
        }
        private byte[] vectorAccess(byte[] plan,double x0,double y0,double x1,double y1,int credit,BooleanSupplier cancelled) {
            checkThread();Objects.requireNonNull(cancelled);if(token==0)throw new IllegalStateException("Closed span review");
            checkCancelled(cancelled);byte[] result;db.beginTransactionNonExclusive();
            try {
                SpanRoot current=spanRoot(doc.toString());
                if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                SpanSource source=new SpanSource(doc.toString(),current,cancelled);
                long hi=doc.getMostSignificantBits(),lo=doc.getLeastSignificantBits();
                if(plan==null)source.metadataWalkOnly=true;
                result=plan==null?SpanPort.vectorPlan(token,hi,lo,root.revision,x0,y0,x1,y1,credit,source):SpanPort.vectorRead(token,hi,lo,root.revision,plan,source);
                checkCancelled(cancelled);db.setTransactionSuccessful();
            } finally {db.endTransaction();}
            checkCancelled(cancelled);return result;
        }
        void visitVectors(double x0,double y0,double x1,double y1,BooleanSupplier cancelled,SpanPort.VectorVisitor visitor){
            checkThread();Objects.requireNonNull(cancelled);Objects.requireNonNull(visitor);
            if(token==0)throw new IllegalStateException("Closed span review");checkCancelled(cancelled);
            db.beginTransactionNonExclusive();
            try{
                SpanRoot current=spanRoot(doc.toString());
                if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                SpanSource source=new SpanSource(doc.toString(),current,cancelled);source.metadataWalkOnly=true;
                SpanPort.visitVectors(token,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,x0,y0,x1,y1,source,visitor);
                checkCancelled(cancelled);db.setTransactionSuccessful();
            }finally{db.endTransaction();}
            checkCancelled(cancelled);
        }
        long vectorRevision(){checkThread();if(token==0||stale)throw new IllegalStateException("Inactive vector generation");return root.revision;}
        SpanBatch query(long scene,long camera,long context,double x0,double y0,double x1,double y1,
                        int groups,int packets,BooleanSupplier cancelled) {
            checkThread();Objects.requireNonNull(cancelled);
            if(token==0||scene<0||camera<0||context<0) throw new IllegalStateException("Invalid span review intent");
            checkCancelled(cancelled);byte[] result;
            db.beginTransactionNonExclusive();
            try {
                SpanRoot current=spanRoot(doc.toString());
                if(stale||!root.sameGeneration(current)) throw new SQLiteException("Stale span generation");
                result=SpanPort.query(token,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,x0,y0,x1,y1,groups,packets,
                        new SpanSource(doc.toString(),current,cancelled));
                checkCancelled(cancelled);db.setTransactionSuccessful();
            } finally {db.endTransaction();}
            checkCancelled(cancelled);return new SpanBatch(doc,root.revision,scene,camera,context,x0,y0,x1,y1,result);
        }
        SpanBatch completeViewport(long scene,long camera,long context,double x0,double y0,double x1,double y1,
                                   BooleanSupplier cancelled) {
            return completeViewport(scene,camera,context,x0,y0,x1,y1,cancelled,SpanPort.COMPLETE_PACKETS,SpanPort.COMPLETE_PACKETS);
        }
        private SpanBatch completeViewport(long scene,long camera,long context,double x0,double y0,double x1,double y1,
                                           BooleanSupplier cancelled,int groupCredit,int packetCredit) {
            checkThread();Objects.requireNonNull(cancelled);
            if(token==0||scene<0||camera<0||context<0)throw new IllegalStateException("Invalid span review intent");
            checkCancelled(cancelled);byte[] result;
            db.beginTransactionNonExclusive();
            try {
                SpanRoot current=spanRoot(doc.toString());
                if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                result=SpanPort.completeViewport(token,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,
                        x0,y0,x1,y1,new SpanSource(doc.toString(),current,cancelled),groupCredit,packetCredit);
                checkCancelled(cancelled);db.setTransactionSuccessful();
            } finally {db.endTransaction();}
            checkCancelled(cancelled);return new SpanBatch(doc,root.revision,scene,camera,context,x0,y0,x1,y1,result);
        }
        // The only storage-worker route into the viewport exchange: the
        // complete wire bytes are tied to this pinned UUID/revision and the
        // exact quantized window (or authorized conservative prefetch) used by the v1 shader. Never stamp arbitrary
        // bytes returned by a different query/document with a new intent.
        int stageDemand(ViewportCoordinator.Intent intent,long serial,BooleanSupplier cancelled,boolean prefetch) {
            checkThread();if(!doc.equals(intent.doc())||root.revision!=intent.revision()||stale||token==0)
                throw new IllegalStateException("Viewport source generation mismatch");
            checkCancelled(cancelled);
            try {
                int result;
                db.beginTransactionNonExclusive();
                try {
                    SpanRoot current=spanRoot(doc.toString());
                    if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                    result=SpanPort.prepareDemandStage(token,serial,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),
                            root.revision,intent.scene(),intent.camera(),intent.context(),prefetch,
                            new SpanSource(doc.toString(),current,cancelled));
                    checkCancelled(cancelled);db.setTransactionSuccessful();
                } finally {db.endTransaction();}
                checkCancelled(cancelled);
                return result==SpanPort.READY?SpanPort.finishStage(token,serial):result;
            } finally {SpanPort.discardStage(token,serial);}
        }
        // Explicit legacy expanded-credit route for direct diagnostic tests.
        int stageViewport(ViewportCoordinator.Intent intent,long serial,BooleanSupplier cancelled,boolean prefetch) {
            checkThread();if(!doc.equals(intent.doc())||root.revision!=intent.revision()||stale||token==0)
                throw new IllegalStateException("Viewport source generation mismatch");
            double x0=intent.minX(),y0=intent.minY(),x1=intent.maxX(),y1=intent.maxY();
            if(prefetch){
                double dx=(x1-x0)*.25,dy=(y1-y0)*.25;
                try {return stageWindow(intent,serial,x0-dx,y0-dy,x1+dx,y1+dy,cancelled,1024,4096);}
                catch(SpanPort.CapacityException capacity){checkCancelled(cancelled);}
            }
            return stageWindow(intent,serial,x0,y0,x1,y1,cancelled,SpanPort.COMPLETE_PACKETS,SpanPort.COMPLETE_PACKETS);
        }
        private int stageWindow(ViewportCoordinator.Intent intent,long serial,double x0,double y0,double x1,double y1,
                                BooleanSupplier cancelled,int groups,int packets) {
            checkCancelled(cancelled);
            try {
                int result;
                db.beginTransactionNonExclusive();
                try {
                    SpanRoot current=spanRoot(doc.toString());
                    if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                    result=SpanPort.prepareStage(token,serial,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,
                            intent.scene(),intent.camera(),intent.context(),x0,y0,x1,y1,groups,packets,new SpanSource(doc.toString(),current,cancelled));
                    checkCancelled(cancelled);db.setTransactionSuccessful();
                } finally {db.endTransaction();}
                // Never let a decoded scene escape before the canonical read
                // transaction has ended successfully. A stale ticket or an
                // exception at any step drops the private native wire.
                checkCancelled(cancelled);
                return result==SpanPort.READY?SpanPort.finishStage(token,serial):result;
            } finally {SpanPort.discardStage(token,serial);}
        }
        // One ordered slice per pinned SQL transaction. No canonical read
        // transaction waits for GL credit. A committed edit invalidates the
        // cursor before changing the derived generation.
        int stageOrderedSlice(ViewportCoordinator.Intent intent,long serial,BooleanSupplier cancelled){
            checkThread();if(!doc.equals(intent.doc())||root.revision!=intent.revision()||stale||token==0)
                throw new IllegalStateException("Ordered viewport source generation mismatch");
            checkCancelled(cancelled);
            try{
                int result;db.beginTransactionNonExclusive();
                try{
                    SpanRoot current=spanRoot(doc.toString());
                    if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                    result=SpanPort.prepareOrderedStage(token,serial,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,
                            intent.scene(),intent.camera(),intent.context(),new SpanSource(doc.toString(),current,cancelled));
                    checkCancelled(cancelled);db.setTransactionSuccessful();
                }finally{db.endTransaction();}
                checkCancelled(cancelled);return result==SpanPort.READY?SpanPort.finishStage(token,serial):result;
            }finally{SpanPort.discardStage(token,serial);}
        }
        // Review-only synchronous visitor. No UI/GL thread may call this in
        // production. A caller may compose private offscreen output, never
        // present a prefix, and must discard it on rollback or cancellation.
        long visitOrdered(ViewportCoordinator.Intent intent,BooleanSupplier cancelled,java.util.function.Consumer<byte[]> consume){
            checkThread();Objects.requireNonNull(consume);
            if(!doc.equals(intent.doc())||root.revision!=intent.revision()||stale||token==0)
                throw new IllegalStateException("Ordered viewport source generation mismatch");
            checkCancelled(cancelled);long pages;
            db.beginTransactionNonExclusive();
            try{
                SpanRoot current=spanRoot(doc.toString());
                if(stale||!root.sameGeneration(current))throw new SQLiteException("Stale span generation");
                pages=SpanPort.visitOrdered(token,doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,
                        intent.minX(),intent.minY(),intent.maxX(),intent.maxY(),new SpanSource(doc.toString(),current,cancelled),consume);
                checkCancelled(cancelled);db.setTransactionSuccessful();
            }finally{db.endTransaction();}
            checkCancelled(cancelled);return pages;
        }
        boolean valid(){checkThread();return token!=0&&!stale;}
        long[] counters() {checkThread();if(token==0)throw new IllegalStateException("Closed span review");return SpanPort.counters(token);}
        @Override public void close() {checkThread();if(token!=0){SpanPort.close(token);token=0;if(activeSpanReview==this)activeSpanReview=null;}}
    }
    /** Explicit experimental entry point. directory must be an isolated,
     * app-private derived directory, not the authoritative catalog path.
     * Never call while the production resident sidecar is in use. */
    SpanReview prepareSpanReview(File directory,UUID doc,BooleanSupplier cancelled) {
        return prepareSpanReview(directory,doc,cancelled,false);
    }
    SpanReview prepareSpanReopen(File directory,UUID doc,BooleanSupplier cancelled) {
        return prepareSpanReview(directory,doc,cancelled,true);
    }
    private SpanReview prepareSpanReview(File directory,UUID doc,BooleanSupplier cancelled,boolean deferredRaw) {
        checkThread();Objects.requireNonNull(directory);Objects.requireNonNull(doc);Objects.requireNonNull(cancelled);
        if(activeSpanReview!=null) throw new IllegalStateException("Existing span review lease");
        if(!directory.isDirectory()) throw new IllegalArgumentException("Missing private derived directory");
        checkCancelled(cancelled);long token=0;SpanRoot root;
        try {
            db.beginTransactionNonExclusive();
            try {
                String key=doc.toString();root=spanRoot(key);
                try(Cursor c=db.rawQuery("SELECT count(*) FROM stroke WHERE doc=?",new String[]{key})) {
                    if(!c.moveToFirst()||c.getLong(0)!=root.count) throw new SQLiteException("Unlinked span records");
                }
                SpanSource source=new SpanSource(key,root,cancelled);source.metadataWalkOnly=deferredRaw;
                token=deferredRaw?SpanPort.prepareReopen(directory.getAbsolutePath(),doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,root.ceiling,root.head,root.tail,root.count,source):
                        SpanPort.prepare(directory.getAbsolutePath(),doc.getMostSignificantBits(),doc.getLeastSignificantBits(),root.revision,root.ceiling,root.head,root.tail,root.count,source);
                if(token==0) throw new IllegalStateException("No span generation");
                checkCancelled(cancelled);db.setTransactionSuccessful();
            } finally {db.endTransaction();}
            checkCancelled(cancelled);activeSpanReview=new SpanReview(doc,root,token);return activeSpanReview;
        } catch(RuntimeException|Error e) {if(token!=0)SpanPort.close(token);throw e;}
    }

    /** Caller's coalescer supplies monotonically increasing per-document view sequence. */
    public boolean saveView(UUID id,long seq,double x,double y,double zoom) {
        checkThread();
        if (seq<=0 || !Double.isFinite(x) || !Double.isFinite(y) || !(zoom>=.1 && zoom<=16))
            throw new IllegalArgumentException("Invalid view");
        try(SQLiteStatement s=db.compileStatement("UPDATE document SET view_seq=?,pan_x=?,pan_y=?,zoom=?" +
                " WHERE uuid=? AND view_seq<?")) {
            s.bindLong(1,seq); s.bindDouble(2,x); s.bindDouble(3,y); s.bindDouble(4,zoom);
            s.bindString(5,id.toString()); s.bindLong(6,seq);
            return s.executeUpdateDelete()==1;
        }
    }
    /** Bounded edit lease. Two slots allow a private candidate during an opt-in production switch. */
    final class PagedEditor implements AutoCloseable {
        final UUID doc;private long token;private UUID saveToken;private long saveBase=-1;
        private PagedEditor(UUID doc,long token){this.doc=doc;this.token=token;}
        private void active(){checkThread();if(token==0||!pagedEditors.contains(this))throw new IllegalStateException("Inactive paged edit lease");}
        long[] state(){active();return PagedPort.state(token);}
        long token(){active();return token;}
        void refill(){if(state()[6]==0){long first=reserve(doc,65536);if(!PagedPort.refill(token,first,first+65535))throw new IllegalStateException("Paged ID block not installed");}}
        int append(byte[] header,int samples,ChunkSource source){active();return PagedPort.append(token,header,samples,source);}
        int command(int op,long[] ids){
            long[] r=state();
            if(r[0]!=r[1])return PagedPort.command(token,r[0],op,ids,null);
            db.beginTransactionNonExclusive();
            try {
                SpanRoot pinned=spanRoot(doc.toString());
                if(pinned.revision!=r[0]||pinned.head!=r[2]||pinned.tail!=r[3]||pinned.count!=r[4]||pinned.ceiling<r[5])
                    throw new SQLiteException("Paged edit revision conflict");
                int result=PagedPort.command(token,r[0],op,ids,new SpanSource(doc.toString(),pinned,()->false));
                db.setTransactionSuccessful();return result;
            } finally {db.endTransaction();}
        }
        // Worker-only exact erasing. Caller must drain pending saves first,
        // suspend input and ensure a valid derived generation is available.
        // No edit can be published from a partial or cancelled selection.
        int erase(double[] path,double tolerance,BooleanSupplier cancelled){
            Objects.requireNonNull(path);Objects.requireNonNull(cancelled);long[] r=state();
            if(r[0]!=r[1])return 1; // Conflict, as for other pinned commands
            SpanReview review=activeSpanReview;
            if(review==null||!doc.equals(review.doc)||review.stale||review.token==0)return 1;
            db.beginTransactionNonExclusive();
            try{
                SpanRoot pinned=spanRoot(doc.toString());
                if(pinned.revision!=r[0]||pinned.head!=r[2]||pinned.tail!=r[3]||pinned.count!=r[4]||pinned.ceiling<r[5]||!review.root.sameGeneration(pinned))
                    throw new SQLiteException("Paged eraser revision conflict");
                int result=PagedPort.erase(token,review.token,r[0],path,tolerance,new SpanSource(doc.toString(),pinned,cancelled));
                db.setTransactionSuccessful();return result;
            }finally{db.endTransaction();}
        }
        int drain(){
            active();int count=0;
            for(long[] g;(g=PagedPort.delta(token))!=null;){
                if(saveToken==null){saveBase=g[0];saveToken=UUID.randomUUID();}
                if(saveBase!=g[0])throw new IllegalStateException("Changed pending save identity");
                CanonicalSave.persist(DocumentDatabase.this,doc,saveToken,g,PagedPort.rows(token));
                PagedPort.ack(token);saveToken=null;saveBase=-1;count++;
            }
            return count;
        }
        @Override public void close(){active();PagedPort.close(token);token=0;pagedEditors.remove(this);}
    }
    PagedEditor preparePagedEditor(SpanReview validated,int reserveCount){
        checkThread();Objects.requireNonNull(validated);
        if(pagedEditors.size()>=2||validated!=activeSpanReview||validated.stale||validated.token==0)
            throw new IllegalStateException("A validated span lease is required");
        SpanRoot actual=spanRoot(validated.doc.toString());
        if(!validated.root.sameGeneration(actual))throw new SQLiteException("Stale paged edit source");
        long first=reserve(validated.doc,reserveCount);
        long token=PagedPort.open(validated.token,first,Math.addExact(first,reserveCount-1L));
        if(token==0)throw new IllegalStateException("Paged editor not opened");
        PagedEditor editor=new PagedEditor(validated.doc,token);pagedEditors.add(editor);return editor;
    }
    @Override public void close() { checkThread(); for(PagedEditor editor:java.util.List.copyOf(pagedEditors))editor.close();if(activeSpanReview!=null)activeSpanReview.close();db.close(); }
}
