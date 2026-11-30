// Host-only exchange claimant. The Mesa fixture tests the actual GPU owner.
#include "tablet/viewport_exchange.hpp"
#include <jni.h>
using namespace engine::tablet::spans;
namespace {std::unique_ptr<PreparedViewport> claim;}
extern "C" JNIEXPORT jlongArray JNICALL Java_com_infinipaint_storage_ViewportCoordinatorTest_claim(JNIEnv* env,jclass){
    if(claim)return nullptr;
    claim=streamedViewportExchange().claim();if(!claim)return nullptr;
    const auto& t=claim->ticket;
    const auto& batch=claim->batch;
    const auto vertexCount=batch.compact?batch.chords.size()*V1Chord{}.size():batch.vertices.size();
    const jlong values[]={jlong(t.serial),jlong(t.stamp.revision),jlong(t.stamp.camera),jlong(t.stamp.context),
                         jlong(vertexCount),jlong(batch.compact)};
    auto out=env->NewLongArray(6);if(out)env->SetLongArrayRegion(out,0,6,values);return out;
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_ViewportCoordinatorTest_retire(JNIEnv*,jclass,jboolean commit){
    if(!claim)return JNI_FALSE;
    auto& ex=streamedViewportExchange();bool ok=commit&&ex.commit(claim->ticket,[]() noexcept {});ex.retire(claim);return ok?JNI_TRUE:JNI_FALSE;
}

extern "C" JNIEXPORT jlongArray JNICALL Java_com_infinipaint_storage_ViewportCoordinatorTest_claimOrdered(JNIEnv* env,jclass){
    if(claim)return nullptr;
    claim=streamedViewportExchange().claim();if(!claim)return nullptr;
    const jlong values[]={jlong(claim->ordered),jlong(claim->terminal),jlong(claim->range),jlong(claim->batch.vertices.size())};
    auto out=env->NewLongArray(4);if(out)env->SetLongArrayRegion(out,0,4,values);return out;
}
extern "C" JNIEXPORT jboolean JNICALL Java_com_infinipaint_storage_ViewportCoordinatorTest_retireOrdered(JNIEnv*,jclass,jboolean commit){
    if(!claim)return JNI_FALSE;
    auto& ex=streamedViewportExchange();bool ok=commit&&ex.commitOrdered(claim->ticket,[]() noexcept {});ex.retire(claim);return ok?JNI_TRUE:JNI_FALSE;
}
