// Host-only direct SQLite test binding, not Android API implementation.
#include <jni.h>
#include <sqlite3.h>
#include <cstdint>
namespace {
template<class T> T* ptr(jlong n){return reinterpret_cast<T*>(static_cast<uintptr_t>(n));}
template<class T> jlong handle(T* p){return static_cast<jlong>(reinterpret_cast<uintptr_t>(p));}
void error(JNIEnv* e,const char* msg){if(e->ExceptionCheck())return;auto c=e->FindClass("android/database/sqlite/SQLiteException");if(c){e->ThrowNew(c,msg);e->DeleteLocalRef(c);}}
void check(JNIEnv* e,sqlite3_stmt* s,int rc){if(rc!=SQLITE_OK)error(e,sqlite3_errmsg(sqlite3_db_handle(s)));}
struct Utf {JNIEnv* e;jstring value;const char* p;Utf(JNIEnv* env,jstring v):e(env),value(v),p(v?e->GetStringUTFChars(v,nullptr):nullptr){}~Utf(){if(p)e->ReleaseStringUTFChars(value,p);}};
}
#define SQL(name) Java_android_database_sqlite_SQLiteDatabase_##name
extern "C" {
JNIEXPORT jlong JNICALL SQL(openNative)(JNIEnv* e,jclass,jstring path,jint flags){Utf p(e,path);if(!p.p)return 0;sqlite3* db=nullptr;int f=(flags&1)?SQLITE_OPEN_READONLY:SQLITE_OPEN_READWRITE;if(flags&4)f|=SQLITE_OPEN_CREATE;
    int rc=sqlite3_open_v2(p.p,&db,f,nullptr);if(rc!=SQLITE_OK){error(e,db?sqlite3_errmsg(db):"SQLite open failed");if(db)sqlite3_close(db);return 0;}return handle(db);}
JNIEXPORT void JNICALL SQL(closeNative)(JNIEnv* e,jclass,jlong db){auto d=ptr<sqlite3>(db);if(sqlite3_close(d)!=SQLITE_OK)error(e,"SQLite close failed (leaked statement)");}
JNIEXPORT jlong JNICALL SQL(prepareNative)(JNIEnv* e,jclass,jlong db,jstring sql){Utf q(e,sql);if(!q.p)return 0;auto d=ptr<sqlite3>(db);sqlite3_stmt* s=nullptr;if(sqlite3_prepare_v2(d,q.p,-1,&s,nullptr)!=SQLITE_OK){error(e,sqlite3_errmsg(d));return 0;}return handle(s);}
JNIEXPORT void JNICALL SQL(finalizeNative)(JNIEnv*,jclass,jlong s){sqlite3_finalize(ptr<sqlite3_stmt>(s));}
JNIEXPORT jint JNICALL SQL(stepNative)(JNIEnv* e,jclass,jlong s){auto v=ptr<sqlite3_stmt>(s);auto rc=sqlite3_step(v);if(rc!=SQLITE_ROW&&rc!=SQLITE_DONE)error(e,sqlite3_errmsg(sqlite3_db_handle(v)));return rc;}
JNIEXPORT void JNICALL SQL(resetNative)(JNIEnv* e,jclass,jlong s){auto v=ptr<sqlite3_stmt>(s);check(e,v,sqlite3_reset(v));}
JNIEXPORT void JNICALL SQL(bindLongNative)(JNIEnv* e,jclass,jlong s,jint i,jlong v){auto p=ptr<sqlite3_stmt>(s);check(e,p,sqlite3_bind_int64(p,i,v));}
JNIEXPORT void JNICALL SQL(bindDoubleNative)(JNIEnv* e,jclass,jlong s,jint i,jdouble v){auto p=ptr<sqlite3_stmt>(s);check(e,p,sqlite3_bind_double(p,i,v));}
JNIEXPORT void JNICALL SQL(bindStringNative)(JNIEnv* e,jclass,jlong s,jint i,jstring v){Utf text(e,v);if(!text.p)return;auto p=ptr<sqlite3_stmt>(s);check(e,p,sqlite3_bind_text(p,i,text.p,-1,SQLITE_TRANSIENT));}
JNIEXPORT void JNICALL SQL(bindBlobNative)(JNIEnv* e,jclass,jlong s,jint i,jbyteArray v){auto p=ptr<sqlite3_stmt>(s);auto n=e->GetArrayLength(v);auto b=e->GetByteArrayElements(v,nullptr);if(!b)return;auto rc=sqlite3_bind_blob(p,i,b,n,SQLITE_TRANSIENT);e->ReleaseByteArrayElements(v,b,JNI_ABORT);check(e,p,rc);}
JNIEXPORT void JNICALL SQL(bindNullNative)(JNIEnv* e,jclass,jlong s,jint i){auto p=ptr<sqlite3_stmt>(s);check(e,p,sqlite3_bind_null(p,i));}
JNIEXPORT jlong JNICALL SQL(longNative)(JNIEnv*,jclass,jlong s,jint i){return sqlite3_column_int64(ptr<sqlite3_stmt>(s),i);}
JNIEXPORT jdouble JNICALL SQL(doubleNative)(JNIEnv*,jclass,jlong s,jint i){return sqlite3_column_double(ptr<sqlite3_stmt>(s),i);}
JNIEXPORT jstring JNICALL SQL(stringNative)(JNIEnv* e,jclass,jlong s,jint i){auto p=sqlite3_column_text(ptr<sqlite3_stmt>(s),i);return p?e->NewStringUTF(reinterpret_cast<const char*>(p)):nullptr;}
JNIEXPORT jbyteArray JNICALL SQL(blobNative)(JNIEnv* e,jclass,jlong s,jint i){auto p=ptr<sqlite3_stmt>(s);if(sqlite3_column_type(p,i)==SQLITE_NULL)return nullptr;auto b=sqlite3_column_blob(p,i);int n=sqlite3_column_bytes(p,i);auto a=e->NewByteArray(n);if(a&&n)e->SetByteArrayRegion(a,0,n,static_cast<const jbyte*>(b));return a;}
JNIEXPORT jlong JNICALL SQL(lastNative)(JNIEnv*,jclass,jlong db){return sqlite3_last_insert_rowid(ptr<sqlite3>(db));}
JNIEXPORT jint JNICALL SQL(changesNative)(JNIEnv*,jclass,jlong db){return sqlite3_changes(ptr<sqlite3>(db));}
}
