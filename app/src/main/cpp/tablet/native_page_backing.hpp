#pragma once
#include "tablet/generation_wire.hpp"
#include <sys/file.h>
#include <sys/stat.h>
#include <string>

namespace engine::tablet::spatial {
// Candidate Android-compatible derived backing. One exclusive worker owns a
// private directory. The authoritative document database is never opened here.
// Rollback records precede any overwrite of an old page; fsync of the main
// image precedes journal unlink and directory fsync. New pages need no undo
// payload: rollback truncates to the original file length. No whole-image
// checkpoint. Combined file lengths, rounded to filesystem allocation units,
// are reserved BEFORE extension. Filesystem metadata/power-loss certification
// on device is a separate gate.
class NativePageBacking final:public PageBacking {
public:
    enum class Point {JournalReady,RecordReady,PageWritten,ManifestWritten,MainSynced,JournalRemoved,RollbackPage};
    using Hook=void(*)(Point,void*);
private:
    static constexpr const char* mainName="pages.bin",*journalName="pages.rollback";
    static constexpr uint64_t journalMagic=0x314c4c4f525049ull; // IPROLL1, LE
    static constexpr size_t baseHeaderBytes=pageBytes+64,counterBytes=72,headerBytes=baseHeaderBytes+counterBytes,recordBytes=pageBytes+40;
    int dir_=-1,main_=-1,journal_=-1;
    uint64_t limit_,unit_=4096,oldSize_=0,loggedCount_=0;
    document::Digest headerDigest_{};
    bool active_=false,poisoned_=false;
    std::vector<uint8_t> logged_;
    bool adaptive_=false;
    static constexpr uint64_t freeReserve=256ull<<20;
    Hook hook_;void* hookArg_;
    static void require(bool ok){if(!ok)throw Failure::Invalid;}
    static void io(bool ok){if(!ok)throw errno==ENOSPC||errno==EDQUOT?Failure::Capacity:Failure::Io;}
    static void closeFd(int& fd)noexcept{if(fd>=0)::close(fd);fd=-1;}
    static void sync(int fd){int r;do{r=::fsync(fd);}while(r<0&&errno==EINTR);io(r==0);}
    static void resize(int fd,uint64_t n){int r;do{r=::ftruncate(fd,off_t(n));}while(r<0&&errno==EINTR);io(r==0);}
    static uint64_t size(int fd){struct stat st{};io(::fstat(fd,&st)==0);require(S_ISREG(st.st_mode)&&st.st_size>=0);return uint64_t(st.st_size);}
    static uint64_t allocated(int fd){struct stat st{};io(::fstat(fd,&st)==0);require(st.st_blocks>=0);return uint64_t(st.st_blocks)*512;}
    static void transfer(int fd,void* data,size_t n,uint64_t offset,bool write){
        auto* p=static_cast<uint8_t*>(data);
        while(n){auto r=write?::pwrite(fd,p,n,off_t(offset)): ::pread(fd,p,n,off_t(offset));
            if(r<0&&errno==EINTR)continue;
            if(r==0)throw Failure::Io;
            io(r>0);n-=size_t(r);offset+=uint64_t(r);p+=r;}
    }
    static void readBytes(int fd,std::span<uint8_t> b,uint64_t off){transfer(fd,b.data(),b.size(),off,false);}
    static void writeBytes(int fd,std::span<const uint8_t> b,uint64_t off){transfer(fd,const_cast<uint8_t*>(b.data()),b.size(),off,true);}
    static uint64_t get64(std::span<const uint8_t> b){uint64_t v=0;for(size_t i=0;i<8;++i)v|=uint64_t(b[i])<<(i*8);return v;}
    static void put64(std::span<uint8_t> b,uint64_t v){for(size_t i=0;i<8;++i){b[i]=uint8_t(v);v>>=8;}}
    template<size_t N> static void seal(std::array<uint8_t,N>& b){document::SourceDigest h;h.update(std::span(b).first(N-32));auto d=h.finish();std::copy(d.begin(),d.end(),b.end()-32);}
    template<size_t N> static bool sealed(const std::array<uint8_t,N>& b){document::SourceDigest h;h.update(std::span(b).first(N-32));auto d=h.finish();return std::equal(d.begin(),d.end(),b.end()-32);}
    uint64_t rounded(uint64_t n)const{if(n>limit_)throw Failure::Capacity;return n?((n-1)/unit_+1)*unit_:0;}
    void admit(uint64_t mainSize,uint64_t journalSize){
        try{const auto a=rounded(mainSize),b=rounded(journalSize);if(a>limit_||b>limit_-a)throw Failure::Capacity;}
        catch(Failure f){if(f==Failure::Capacity)++quotaRefusals;throw;}
    }
    void observe(){auto m=size(main_),j=journal_>=0?size(journal_):0;admit(m,j);peakReserved=std::max(peakReserved,rounded(m)+rounded(j));
        auto blocks=allocated(main_)+(journal_>=0?allocated(journal_):0);peakAllocated=std::max(peakAllocated,blocks);
        if(blocks>limit_)throw Failure::Capacity;}
    void signal(Point p){if(hook_)hook_(p,hookArg_);}
    void writeCounter(uint64_t count){std::array<uint8_t,counterBytes> c{};put64(c,count);std::copy(headerDigest_.begin(),headerDigest_.end(),c.begin()+8);seal(c);writeBytes(journal_,c,baseHeaderBytes);}
    void removeJournal(){io(::unlinkat(dir_,journalName,0)==0);closeFd(journal_);sync(dir_);}
    // Validate the ENTIRE durable prefix before restoring any bytes. An
    // incomplete final append cannot have authorized an old-page overwrite.
    void rollback(){
        const auto bytes=size(journal_);require(bytes>=headerBytes);
        std::array<uint8_t,baseHeaderBytes> h{};readBytes(journal_,h,0);
        require(sealed(h)&&get64(h)==journalMagic);
        auto original=get64(std::span(h).subspan(8));require(original<=limit_&&original%pageBytes==0&&size(main_)>=original);
        admit(original,bytes);
        // The sealed durable count is published before any main-page write.
        // A missing previously admitted record is corruption, not an
        // incomplete append. Only an unadmitted trailing record is ignored.
        std::array<uint8_t,counterBytes> c{};readBytes(journal_,c,baseHeaderBytes);
        require(sealed(c)&&std::equal(c.begin()+8,c.begin()+40,h.end()-32));
        const auto records=get64(c);require(records<=original/pageBytes&&records<=limit_/pageBytes);
        const auto committed=headerBytes+records*recordBytes;require(bytes>=committed&&bytes-committed<=recordBytes);
        std::vector<uint8_t> seen(indexBitmapBytes(original/pageBytes),0);std::array<uint8_t,recordBytes> r{};
        for(uint64_t i=0;i<records;++i){readBytes(journal_,r,headerBytes+i*recordBytes);const auto id=get64(r);
            require(sealed(r)&&id>0&&id<original/pageBytes&&testAndSet(seen,id));}
        for(uint64_t i=0;i<records;++i){readBytes(journal_,r,headerBytes+i*recordBytes);const auto id=get64(r);writeBytes(main_,std::span(r).subspan(8,pageBytes),id*pageBytes);signal(Point::RollbackPage);}
        if(original)writeBytes(main_,std::span(h).subspan(32,pageBytes),0);
        resize(main_,original);sync(main_);removeJournal();++recoveries;
    }
    void recover(){
        journal_=::openat(dir_,journalName,O_RDWR|O_CLOEXEC|O_NOFOLLOW);
        if(journal_<0){if(errno==ENOENT)return;io(false);}
        rollback();
    }
    void usable()const{require(!poisoned_&&main_>=0);}
    // Only a source-verified opener may abandon a corrupt derived journal.
    // Main truncation precedes journal removal, so process death cannot
    // leave a plausible old manifest paired with a partially reset journal.
    void resetCorruptDerived(){
        require(main_>=0&&!active_);resize(main_,0);sync(main_);
        if(journal_>=0)removeJournal();else sync(dir_);
        ++discards;observe();
    }
public:
    uint64_t peakReserved=0,peakAllocated=0,reads=0,writes=0,undoPages=0,recoveries=0,quotaRefusals=0,discards=0;
    // A zero requested quota selects the production, available-space policy.
    // Explicit nonzero quotas remain deterministic for diagnostics and callers.
    explicit NativePageBacking(const char* directory,uint64_t limit=diskLimit,Hook hook=nullptr,void* arg=nullptr,bool canonicalVerified=false):limit_(std::min(limit,maxIndexBytes)),adaptive_(limit==0),hook_(hook),hookArg_(arg){
        try{
            require(directory&&*directory);dir_=::open(directory,O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);io(dir_>=0);
            struct statvfs v{};io(::fstatvfs(dir_,&v)==0);require(v.f_frsize>0&&v.f_frsize<=pageBytes);unit_=v.f_frsize;
            main_=::openat(dir_,mainName,O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);io(main_>=0);
            io(::flock(main_,LOCK_EX|LOCK_NB)==0);const auto existing=size(main_);
            if(adaptive_){
                struct stat j{};uint64_t journalSize=0;
                if(::fstatat(dir_,journalName,&j,AT_SYMLINK_NOFOLLOW)==0){require(S_ISREG(j.st_mode)&&j.st_size>=0);journalSize=uint64_t(j.st_size);}
                else if(errno!=ENOENT)io(false);
                limit_=availableBudget(existing,journalSize,freeBytes(v));
            }
            try{recover();require(size(main_)%pageBytes==0);observe();}
            catch(Failure f){if(!canonicalVerified||(f!=Failure::Invalid&&f!=Failure::Capacity))throw;resetCorruptDerived();}
        }catch(...){closeFd(journal_);closeFd(main_);closeFd(dir_);throw;}
    }
    ~NativePageBacking()override{abort();closeFd(journal_);closeFd(main_);closeFd(dir_);}
    NativePageBacking(const NativePageBacking&)=delete;NativePageBacking& operator=(const NativePageBacking&)=delete;
    // The caller must first validate the authoritative source and drop all
    // catalog readers. Unlike a transaction rollback, this intentionally
    // abandons a *derived* generation to release the journal overlap budget.
    // Empty or interrupted output is rebuilt from canonical records on reopen.
    // The exclusive file lock remains held; never unlink the locked inode.
    bool discardDerived(){
        usable();require(!active_&&journal_<0);
        if(!size(main_))return false;
        resize(main_,0);sync(main_);sync(dir_);++discards;observe();return true;
    }
    std::optional<GenerationState> load()override{
        usable();require(!active_&&journal_<0);auto n=size(main_);if(!n)return {};
        require(n>=pageBytes&&n%pageBytes==0);std::array<uint8_t,pageBytes> h{};readBytes(main_,h,0);
        auto s=generation_wire::decode(std::span(h).first(generation_wire::bytes));require(s.valid(limit_));
        auto expected=(s.pages+1)*pageBytes;require(expected<=n);
        // Tail cleanup is after the commit point. If interrupted, the new
        // manifest remains authoritative for this derived image.
        if(n>expected){resize(main_,expected);sync(main_);}observe();return s;
    }
    static uint64_t freeBytes(const struct statvfs& v)noexcept{
        return !v.f_frsize?0:uint64_t(v.f_bavail)>UINT64_MAX/v.f_frsize?UINT64_MAX:uint64_t(v.f_bavail)*v.f_frsize;
    }
    static uint64_t availableBudget(uint64_t mainBytes,uint64_t journalBytes,uint64_t free) noexcept{
        if(mainBytes>maxIndexBytes||journalBytes>maxIndexBytes-mainBytes)return 0;
        const auto owned=mainBytes+journalBytes,extra=free>freeReserve?free-freeReserve:0;
        return owned+std::min(extra,maxIndexBytes-owned);
    }
    uint64_t limit()const noexcept{return limit_;}
    // Recheck actual free storage before growth; another document/app may
    // have consumed available space since activation. Never relax journal credit.
    void growth(uint64_t mainSize,uint64_t journalSize){
        if(!adaptive_)return;
        const auto oldMain=rounded(size(main_)),oldJournal=journal_>=0?rounded(size(journal_)):0;
        const auto newMain=rounded(mainSize),newJournal=rounded(journalSize);
        const auto extra=(newMain>oldMain?newMain-oldMain:0)+(newJournal>oldJournal?newJournal-oldJournal:0);
        if(extra){struct statvfs v{};io(::fstatvfs(dir_,&v)==0);const auto free=freeBytes(v);
            if(free<freeReserve||extra>free-freeReserve){++quotaRefusals;throw Failure::Capacity;}}
    }
    void begin(bool replace)override{
        usable();require(!active_&&journal_<0);
        if(!replace)require(load().has_value());
        oldSize_=size(main_);require(oldSize_%pageBytes==0);admit(oldSize_,headerBytes);growth(oldSize_,headerBytes);
        logged_.assign(indexBitmapBytes(oldSize_/pageBytes),0);
        std::array<uint8_t,baseHeaderBytes> h{};put64(h,journalMagic);put64(std::span(h).subspan(8),oldSize_);
        if(oldSize_)readBytes(main_,std::span(h).subspan(32,pageBytes),0);
        seal(h);std::copy(h.end()-32,h.end(),headerDigest_.begin());loggedCount_=0;
        journal_=::openat(dir_,journalName,O_RDWR|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);io(journal_>=0);
        try{writeBytes(journal_,h,0);writeCounter(0);sync(journal_);sync(dir_);active_=true;observe();signal(Point::JournalReady);}
        catch(...){if(active_)abort();else{closeFd(journal_);if(::unlinkat(dir_,journalName,0)!=0)poisoned_=true;}throw;}
    }
    void get(uint64_t id,Page& page)override{
        usable();require(id>0&&id<limit_/pageBytes&&id<(size(main_)/pageBytes));
        readBytes(main_,std::span(reinterpret_cast<uint8_t*>(&page),pageBytes),id*pageBytes);++reads;
    }
    void put(uint64_t id,const Page& page)override{
        usable();require(active_&&journal_>=0&&id>0);if(id>=limit_/pageBytes)throw Failure::Capacity;
        auto newMain=std::max(size(main_),(id+1)*pageBytes),j=size(journal_);const bool undo=id<oldSize_/pageBytes&&!(logged_[size_t(id/8)]&(1u<<(id%8)));
        admit(newMain,j+(undo?recordBytes:0));growth(newMain,j+(undo?recordBytes:0));
        if(undo){std::array<uint8_t,recordBytes> r{};put64(r,id);readBytes(main_,std::span(r).subspan(8,pageBytes),id*pageBytes);seal(r);
            require(j==headerBytes+loggedCount_*recordBytes);
            try{writeBytes(journal_,r,j);writeCounter(loggedCount_+1);sync(journal_);}
            catch(...){ // The corresponding main page was NOT overwritten.
                try{writeCounter(loggedCount_);resize(journal_,j);sync(journal_);}catch(...){poisoned_=true;}
                throw;
            }
            ++loggedCount_;require(testAndSet(logged_,id));++undoPages;observe();signal(Point::RecordReady);}
        writeBytes(main_,std::span(reinterpret_cast<const uint8_t*>(&page),pageBytes),id*pageBytes);++writes;observe();signal(Point::PageWritten);
    }
    void commit(const GenerationState& state)override{
        usable();require(active_&&journal_>=0&&state.valid(limit_));auto expected=(state.pages+1)*pageBytes;
        require(!state.pages||size(main_)>=expected);admit(std::max(size(main_),expected),size(journal_));growth(std::max(size(main_),expected),size(journal_));
        std::array<uint8_t,pageBytes> h{};auto wire=generation_wire::encode(state);std::copy(wire.begin(),wire.end(),h.begin());
        writeBytes(main_,h,0);observe();signal(Point::ManifestWritten);sync(main_);observe();signal(Point::MainSynced);
        io(::unlinkat(dir_,journalName,0)==0);active_=false;std::vector<uint8_t>().swap(logged_);closeFd(journal_);
        // After unlink the old generation cannot be promised if directory
        // fsync fails. Fail closed; a new owner must revalidate the sidecar.
        try{sync(dir_);}catch(...){poisoned_=true;throw;}
        signal(Point::JournalRemoved);
        try{if(size(main_)>expected){resize(main_,expected);sync(main_);}}catch(...){/* load can safely trim the unused tail */}
    }
    void abort()noexcept override{
        if(!active_)return;
        std::vector<uint8_t>().swap(logged_);try{rollback();}catch(...){poisoned_=true;closeFd(journal_);}active_=false;
    }
};
}
