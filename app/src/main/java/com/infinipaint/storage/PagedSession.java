package com.infinipaint.storage;

import com.infinipaint.demo.NativeBridge;
import java.io.File;
import java.util.UUID;

/** Sole storage-worker owner of the experimental production paged activation.
 * Canonical writes remain authoritative; derived repair is demand driven. */
final class PagedSession {
    record Activation(long scene,long revision) {}
    private final DocumentDatabase db;
    private final File directory;
    private final long slice;
    private DocumentDatabase.PagedEditor editor;
    private DocumentDatabase.SpanReview review;
    PagedSession(DocumentDatabase db,File directory,long slice){this.db=db;this.directory=directory;this.slice=slice;}
    DocumentDatabase.SpanReview review(){
        if(editor==null)throw new IllegalStateException("No paged document");
        if(review!=null&&!review.valid()){review.close();review=null;}
        if(review==null)review=db.prepareSpanReview(directory,editor.doc,()->false);
        return review;
    }
    Activation activate(UUID doc,DocumentDatabase.View view){
        // Before opening/validating a new candidate, not merely before its
        // publication. No derived scan on an inadmissibly small envelope.
        if(!NativeBridge.canPreparePaged(slice))throw new IllegalStateException("Paged resource envelope refused");
        if(!directory.isDirectory()&&!directory.mkdirs())throw new IllegalStateException("Cannot create private derived directory");
        // Target view/root validity is checked before the old lease is closed.
        DocumentDatabase.PagedEditor old=editor,candidate=null;
        UUID oldSelection=db.selected();boolean selected=false;
        if(review!=null){review.close();review=null;}
        try {
            review=db.prepareSpanReview(directory,doc,()->false);
            candidate=db.preparePagedEditor(review,65536);
            long revision=candidate.state()[0];
            if(!NativeBridge.canActivatePaged(candidate.token(),slice))throw new IllegalStateException("Paged activation preflight refused");
            db.select(doc);selected=true;
            long scene=NativeBridge.activatePaged(candidate.token(),slice,view.x,view.y,view.zoom);
            if(scene<=0)throw new IllegalStateException("Paged activation refused");
            editor=candidate;candidate=null;
            if(old!=null)old.close();
            return new Activation(scene,revision);
        }catch(RuntimeException|OutOfMemoryError failure){
            if(editor!=old)throw failure; // native activation already committed; never roll it back blindly
            if(candidate!=null)candidate.close();
            if(review!=null){review.close();review=null;}
            try {if(selected&&oldSelection!=null)db.select(oldSelection);if(old!=null)review();}
            catch(RuntimeException|OutOfMemoryError repair){failure.addSuppressed(repair);}
            throw failure;
        }
    }
    long drain(){
        if(editor==null)return 0;
        editor.drain();
        if(!NativeBridge.refreshPaged(editor.token()))throw new IllegalStateException("Paged revision handoff failed");
        return editor.state()[1];
    }
    void refill(){if(editor!=null)editor.refill();}
    int command(int op,double[] path,double tolerance){
        drain();
        if(op==4)review();
        int result=op==4?editor.erase(path,tolerance,()->false):editor.command(op,null);
        if(result==0&&!NativeBridge.refreshPaged(editor.token()))throw new IllegalStateException("Paged visible edit handoff failed");
        return result;
    }
    void close(){if(editor!=null){drain();if(!NativeBridge.deactivatePaged(editor.token()))throw new IllegalStateException("Paged deactivation refused");editor.close();editor=null;}if(review!=null){review.close();review=null;}}
}
