/**
 *
 * @file
 *
 * @brief Video export JNI layer
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "media/video_export.h"

#include "apps/zxtune-android/zxtune/src/main/jni/defines.h"
#include "apps/zxtune-android/zxtune/src/main/jni/exception.h"

#include "error.h"
#include "string_type.h"

#include <jni.h>

#ifdef ZXTUNE_VIDEO_EXPORT
namespace VideoExport
{
  Media::VideoExport* FromHandle(jlong handle)
  {
    auto* const res = reinterpret_cast<Media::VideoExport*>(handle);
    Jni::CheckArgument(res != nullptr, "Video export is closed");
    return res;
  }

  String GetString(JNIEnv* env, jstring str)
  {
    if (!str)
    {
      return {};
    }
    const auto* const chars = env->GetStringUTFChars(str, nullptr);
    String res(chars);
    env->ReleaseStringUTFChars(str, chars);
    return res;
  }

  template<class F>
  auto Call(JNIEnv* env, F&& func) -> decltype(func())
  {
    try
    {
      return func();
    }
    catch (const Jni::Exception& e)
    {
      Jni::Throw(env, e);
    }
    catch (const Error& e)
    {
      Jni::Throw(env, e);
    }
    catch (const std::exception& e)
    {
      Jni::Throw(env, e);
    }
    return decltype(func())();
  }
}  // namespace VideoExport

EXPORTED jlong JNICALL Java_app_zxtune_export_JniVideoExport_create(JNIEnv* env, jclass /*self*/, jint fd, jint format,
                                                                    jint width, jint height, jint fps,
                                                                    jstring videoParams, jint audioBitrate,
                                                                    jstring title, jstring author)
{
  return VideoExport::Call(env, [&]() -> jlong {
    Media::ExportParameters params;
    params.Format = format == 2 ? Media::Container::MP4
                                : (format == 1 ? Media::Container::WEBM : Media::Container::MATROSKA);
    params.Width = width;
    params.Height = height;
    params.FrameRate = fps;
    params.VideoParameters = VideoExport::GetString(env, videoParams);
    params.AudioBitrate = audioBitrate;
    params.Title = VideoExport::GetString(env, title);
    params.Author = VideoExport::GetString(env, author);
    auto res = Media::VideoExport::Create(params, Media::CreateFileOutput(fd));
    return reinterpret_cast<jlong>(res.release());
  });
}

EXPORTED void JNICALL Java_app_zxtune_export_JniVideoExport_addAudio(JNIEnv* env, jclass /*self*/, jlong handle,
                                                                     jshortArray samples, jint frames)
{
  VideoExport::Call(env, [&]() {
    auto* const exporter = VideoExport::FromHandle(handle);
    Jni::CheckArgument(frames >= 0 && frames * 2 <= env->GetArrayLength(samples), "Invalid samples count");
    auto* const data = env->GetShortArrayElements(samples, nullptr);
    try
    {
      exporter->AddAudio(data, frames);
    }
    catch (...)
    {
      env->ReleaseShortArrayElements(samples, data, JNI_ABORT);
      throw;
    }
    env->ReleaseShortArrayElements(samples, data, JNI_ABORT);
  });
}

EXPORTED void JNICALL Java_app_zxtune_export_JniVideoExport_addFrame(JNIEnv* env, jclass /*self*/, jlong handle,
                                                                     jobject rgba, jint stride)
{
  VideoExport::Call(env, [&]() {
    auto* const exporter = VideoExport::FromHandle(handle);
    const auto* const pixels = static_cast<const uint8_t*>(env->GetDirectBufferAddress(rgba));
    Jni::CheckArgument(pixels != nullptr, "Direct buffer required");
    exporter->AddFrame(pixels, stride);
  });
}

EXPORTED jlong JNICALL Java_app_zxtune_export_JniVideoExport_finish(JNIEnv* env, jclass /*self*/, jlong handle)
{
  return VideoExport::Call(env, [&]() -> jlong {
    auto* const exporter = VideoExport::FromHandle(handle);
    exporter->Finish();
    return static_cast<jlong>(exporter->Size());
  });
}

EXPORTED jlong JNICALL Java_app_zxtune_export_JniVideoExport_size(JNIEnv* env, jclass /*self*/, jlong handle)
{
  return VideoExport::Call(env, [&]() -> jlong { return static_cast<jlong>(VideoExport::FromHandle(handle)->Size()); });
}

EXPORTED void JNICALL Java_app_zxtune_export_JniVideoExport_close(JNIEnv* /*env*/, jclass /*self*/, jlong handle)
{
  // closes output descriptor as well
  delete reinterpret_cast<Media::VideoExport*>(handle);
}
#endif

EXPORTED jboolean JNICALL Java_app_zxtune_export_JniVideoExport_isSupported(JNIEnv* /*env*/, jclass /*self*/)
{
#ifdef ZXTUNE_VIDEO_EXPORT
  return JNI_TRUE;
#else
  return JNI_FALSE;
#endif
}
