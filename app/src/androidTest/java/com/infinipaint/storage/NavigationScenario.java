package com.infinipaint.storage;
import java.nio.*;
import java.util.UUID;

/** Shared deterministic host/device navigation fixture. No owner data. */
final class NavigationScenario {
    private NavigationScenario() {}
    static void require(boolean ok,String label){if(!ok)throw new AssertionError(label);}
    private static byte[] header(){return ByteBuffer.allocate(80).order(ByteOrder.LITTLE_ENDIAN)
        .putInt(1).putInt(1).putInt(1).putInt(1).putInt(2).putFloat(1.9f)
        .putDouble(1).putDouble(.007).putDouble(1).putFloat(.2f).putFloat(.3f).putFloat(.8f).putFloat(.5f)
        .putDouble(0).putDouble(0).array();}
    static UUID fixture(DocumentDatabase db,boolean pen){
        int total=pen?18:40032;UUID doc=db.createDocument();require(db.reserve(doc,total)==1,"seed reservation");
        db.commit(doc,0,1,total,total,w->{for(int i=1;i<=total;i++){
            byte[] h=header();ByteBuffer.wrap(h).order(ByteOrder.LITTLE_ENDIAN)
                .putFloat(48,(i%7)/6f).putFloat(52,(i%11)/10f).putFloat(56,(i%13)/12f).putFloat(60,.25f);
            int n=pen?80:1;
            double x=pen?120+i*10:i<=40000?160+i%211:4300+(i%16)*24;
            double y=pen?150+i%3*24:i<=40000?120+i%137:160+i%2*80;
            ByteBuffer data=ByteBuffer.allocate(n*36).order(ByteOrder.LITTLE_ENDIAN);
            for(int j=0;j<n;j++){
                // Linked ascenders, returning loops, variable pressure and overlapping strokes.
                double t=j*.17;
                data.putDouble(x+(pen?2*t+8*Math.sin(t):0)).putDouble(y+(pen?15*Math.cos(t)+2*Math.sin(3*t):0))
                    .putDouble(1+j*.008).putFloat(pen?(float)(.55+.35*Math.sin(t)):.8f).putFloat(0).putFloat(0);
            }
            w.insertAfter(i,i-1,h,n,k->{require(k==0,"fixture chunk");return data.array();});
        }});return doc;
    }
    static double[] mapping(int i){return new double[]{(i%16)*.5,70+(i%9)*.25,.25+(i%13)*.001};}
}
