#pragma once
// Host reference backend for the optional derived PageBacking port. Android
// uses platform SQLite, not this host C API. No canonical DB is touched.
#include "tablet/generation_wire.hpp"
#include <sqlite3.h>
#include <filesystem>
#include <string>
namespace engine::tablet::spatial::host {
class SqliteBacking final:public PageBacking {
    sqlite3* db_=nullptr;sqlite3_stmt* get_=nullptr,*put_=nullptr;
    std::string path_;bool active_=false;
    uint64_t physicalLimit_;
    static void checked(int rc){if(rc==SQLITE_OK)return;throw rc==SQLITE_FULL||rc==SQLITE_NOMEM?Failure::Capacity:Failure::Io;}
    void exec(const char* sql){checked(sqlite3_exec(db_,sql,nullptr,nullptr,nullptr));}
    sqlite3_stmt* prepare(const char* sql){sqlite3_stmt* s=nullptr;checked(sqlite3_prepare_v2(db_,sql,-1,&s,nullptr));return s;}
    struct Stmt {sqlite3_stmt* p;~Stmt(){sqlite3_finalize(p);}};
    struct Reset {sqlite3_stmt* p;~Reset(){sqlite3_reset(p);sqlite3_clear_bindings(p);}};
    void account(){auto size=fileBytes();peakFileBytes=std::max(peakFileBytes,size);if(size>physicalLimit_)throw Failure::Capacity;}
    void validateRows(uint64_t count){Stmt s{prepare("SELECT count(*),coalesce(min(id),0),coalesce(max(id),0),coalesce(sum(length(data)),0) FROM pages")};if(sqlite3_step(s.p)!=SQLITE_ROW||uint64_t(sqlite3_column_int64(s.p,0))!=count||sqlite3_column_int64(s.p,1)!=(count?1:0)||uint64_t(sqlite3_column_int64(s.p,2))!=count||uint64_t(sqlite3_column_int64(s.p,3))!=count*pageBytes)throw Failure::Invalid;}
public:
    int64_t failAfter=-1;bool failCommit=false;
    uint64_t reads=0,writes=0,peakFileBytes=0;
    explicit SqliteBacking(std::string path,uint64_t limit=diskLimit):path_(std::move(path)),physicalLimit_(limit){
        try{
            checked(sqlite3_open_v2(path_.c_str(),&db_,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOMUTEX,nullptr));
            exec("PRAGMA journal_mode=DELETE; PRAGMA synchronous=FULL; PRAGMA cache_size=-2048; PRAGMA temp_store=FILE;");
            auto pragma=std::string("PRAGMA max_page_count=")+std::to_string(limit/4096);exec(pragma.c_str());
            exec("CREATE TABLE IF NOT EXISTS pages(id INTEGER PRIMARY KEY CHECK(id>0),data BLOB NOT NULL CHECK(length(data)=16384)); CREATE TABLE IF NOT EXISTS manifest(singleton INTEGER PRIMARY KEY CHECK(singleton=1),data BLOB NOT NULL CHECK(length(data)=192));");
            get_=prepare("SELECT data FROM pages WHERE id=?");put_=prepare("INSERT INTO pages(id,data) VALUES(?,?) ON CONFLICT(id) DO UPDATE SET data=excluded.data");account();
        }catch(...){close();throw;}
    }
    ~SqliteBacking()override{close();}
    void close() noexcept{abort();sqlite3_finalize(get_);sqlite3_finalize(put_);get_=put_=nullptr;if(db_)sqlite3_close(db_);db_=nullptr;}
    uint64_t fileBytes()const {uint64_t total=0;for(const auto& suffix:{"","-journal","-wal","-shm"}){std::error_code ec;auto n=std::filesystem::file_size(path_+suffix,ec);if(!ec)total+=n;}return total;}
    std::optional<GenerationState> load()override{
        if(active_)throw Failure::Invalid;
        Stmt s{prepare("SELECT data FROM manifest WHERE singleton=1")};int rc=sqlite3_step(s.p);
        if(rc==SQLITE_DONE){validateRows(0);return {};}
        if(rc!=SQLITE_ROW)throw Failure::Io;
        auto size=sqlite3_column_bytes(s.p,0);if(size!=generation_wire::bytes)throw Failure::Invalid;
        auto state=generation_wire::decode(std::span(static_cast<const uint8_t*>(sqlite3_column_blob(s.p,0)),size));validateRows(state.pages);return state;
    }
    void begin(bool replace)override{
        if(active_)throw Failure::Invalid;
        exec("BEGIN IMMEDIATE");active_=true;
        try{if(replace)exec("DELETE FROM pages; DELETE FROM manifest;");account();}catch(...){abort();throw;}
    }
    void get(uint64_t id,Page& page)override{
        Reset r{get_};checked(sqlite3_bind_int64(get_,1,sqlite3_int64(id)));auto rc=sqlite3_step(get_);
        if(rc==SQLITE_DONE)throw Failure::Invalid;
        if(rc!=SQLITE_ROW)throw Failure::Io;
        if(sqlite3_column_bytes(get_,0)!=pageBytes)throw Failure::Invalid;
        std::memcpy(&page,sqlite3_column_blob(get_,0),pageBytes);++reads;
    }
    void put(uint64_t id,const Page& page)override{
        if(!active_)throw Failure::Invalid;
        if(failAfter==0)throw Failure::Io;
        if(failAfter>0)--failAfter;
        Reset r{put_};checked(sqlite3_bind_int64(put_,1,sqlite3_int64(id)));checked(sqlite3_bind_blob(put_,2,&page,pageBytes,SQLITE_TRANSIENT));
        auto rc=sqlite3_step(put_);if(rc!=SQLITE_DONE)checked(rc);++writes;account();
    }
    void commit(const GenerationState& state)override{
        if(!active_)throw Failure::Invalid;
        validateRows(state.pages);auto wire=generation_wire::encode(state);
        {Stmt s{prepare("INSERT INTO manifest(singleton,data) VALUES(1,?) ON CONFLICT(singleton) DO UPDATE SET data=excluded.data")};checked(sqlite3_bind_blob(s.p,1,wire.data(),wire.size(),SQLITE_TRANSIENT));auto rc=sqlite3_step(s.p);if(rc!=SQLITE_DONE)checked(rc);}
        account();if(failCommit)throw Failure::Io;exec("COMMIT");active_=false;
        // This is observation, not a hard VFS quota; COMMIT may transiently
        // grow the DB or journal. Physical enforcement is still open.
        peakFileBytes=std::max(peakFileBytes,fileBytes());
    }
    void abort()noexcept override{if(active_&&db_)sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);active_=false;}
    void corruptPage(uint64_t id,bool validCrc){Page p{};get(id,p);if(validCrc){p.entries[0].box={-100,-100,-99,-99};p.checksum=p.digest();}else p.checksum^=1;begin(false);try{put(id,p);exec("COMMIT");active_=false;}catch(...){abort();throw;}}
    void removePage(uint64_t id){auto sql=std::string("DELETE FROM pages WHERE id=")+std::to_string(id);exec(sql.c_str());}
};
}
