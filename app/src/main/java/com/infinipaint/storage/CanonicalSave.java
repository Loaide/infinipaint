package com.infinipaint.storage;

import java.util.HashMap;
import java.util.UUID;

/** The one canonical writer protocol for resident and paged edit owners.
 * A delta is pinned until the caller receives a durable commit and acks it. */
final class CanonicalSave {
    interface Rows {
        long[] row(int index);
        byte[] header(int index);
        byte[] data(int index,int ordinal);
    }
    static final Rows RESIDENT=new Rows(){
        public long[] row(int i){return StorePort.row(i);}
        public byte[] header(int i){return StorePort.header(i);}
        public byte[] data(int i,int ordinal){return StorePort.data(i,ordinal);}
    };
    private CanonicalSave(){}
    static void persist(DocumentDatabase db,UUID current,UUID token,long[] g,Rows source) {
        if(g.length!=5)throw new IllegalArgumentException("Invalid canonical delta");
        final int count=Math.toIntExact(g[4]);
        db.commit(current,token,g[0],g[1],g[2],g[3],w->{
            if(g[3]==0){w.clear();return;}
            HashMap<Long,long[]> inserts=new HashMap<>();
            for(int i=0;i<count;i++){
                long[] row=source.row(i);
                if(row.length!=6)throw new IllegalStateException("Invalid canonical delta row");
                if(row[3]==0)continue;
                w.removeIfPresent(row[0]);
                if(row[4]!=0){row[3]=i;if(inserts.put(row[0],row)!=null)throw new IllegalStateException("Duplicate changed row");}
            }
            int written=0;
            for(long[] first:inserts.values()){
                if(inserts.containsKey(first[1]))continue;
                for(long[] r=first;r!=null;r=inserts.get(r[2])){
                    if(++written>inserts.size())throw new IllegalStateException("Cyclic changed order");
                    int index=Math.toIntExact(r[3]);
                    w.insertAfter(r[0],r[1],source.header(index),Math.toIntExact(r[4]),i->source.data(index,i));
                    w.restoreGeometryRevision(r[0],r[5]);
                }
            }
            if(written!=inserts.size())throw new IllegalStateException("Incomplete order");
        });
    }
}
