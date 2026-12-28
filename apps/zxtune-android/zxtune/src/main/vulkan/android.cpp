/**
 *
 * @file
 *
 * @brief Oscilloscope Vulkan renderer JNI entry points
 *
 * @author vitamin.caig@gmail.com
 *
 **/

#include "apps/zxtune-android/zxtune/src/main/vulkan/driver.h"
#include "apps/zxtune-android/zxtune/src/main/vulkan/memory_target.h"
#include "apps/zxtune-android/zxtune/src/main/vulkan/swapchain.h"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>

#define EXPORTED extern "C" JNIEXPORT

namespace VulkanScope
{
  const char LOG_TAG[] = "zxtune.VulkanScope";

  struct Context
  {
    ANativeWindow* Window = nullptr;
    std::unique_ptr<Swapchain> Chain;
    //! video export target instead of window
    std::unique_ptr<Offscreen> Memory;
    std::vector<int16_t> Samples;
    std::vector<float> Shapes;

    ScopeRenderer& Renderer()
    {
      return Chain ? Chain->Renderer() : Memory->Renderer();
    }

    ~Context()
    {
      // surface is destroyed before window release
      Chain.reset();
      Memory.reset();
      if (Window)
      {
        ANativeWindow_release(Window);
      }
    }
  };

  std::string ToString(JNIEnv* env, jstring str)
  {
    if (!str)
    {
      return {};
    }
    const auto* chars = env->GetStringUTFChars(str, nullptr);
    std::string result(chars ? chars : "");
    env->ReleaseStringUTFChars(str, chars);
    return result;
  }

  std::unique_ptr<Context> CreateContext(JNIEnv* env, jobject surface, const DriverParameters& driver)
  {
    auto ctx = std::make_unique<Context>();
    ctx->Window = ANativeWindow_fromSurface(env, surface);
    if (!ctx->Window)
    {
      throw Error("No native window");
    }
    auto lib = OpenDriver(driver);
    Device::Options opts;
    opts.InstanceExtensions = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
    auto* window = ctx->Window;
    opts.CreateSurface = [window](const Api& vk, VkInstance instance) {
      if (!vk.vkCreateAndroidSurfaceKHR)
      {
        throw Error("No Android surface support");
      }
      VkAndroidSurfaceCreateInfoKHR info = {};
      info.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
      info.window = window;
      VkSurfaceKHR result = VK_NULL_HANDLE;
      Check(vk.vkCreateAndroidSurfaceKHR(instance, &info, nullptr, &result), "vkCreateAndroidSurfaceKHR");
      return result;
    };
    ctx->Chain = std::make_unique<Swapchain>(std::make_unique<Device>(std::move(lib), opts));
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "Created: %s", ctx->Chain->GetDescription().c_str());
    return ctx;
  }

  Context* FromHandle(jlong handle)
  {
    return reinterpret_cast<Context*>(handle);
  }

  template<class F>
  auto Call(const char* name, F&& func, decltype(func()) onError) -> decltype(func())
  {
    try
    {
      return func();
    }
    catch (const std::exception& e)
    {
      __android_log_print(ANDROID_LOG_WARN, LOG_TAG, "%s: %s", name, e.what());
      return onError;
    }
  }

  // see VulkanScopeNative.kt
  const jint RESULT_ERROR = -1;
}  // namespace VulkanScope

using namespace VulkanScope;

EXPORTED jlong JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_create(JNIEnv* env, jobject /*self*/, jobject surface,
                                                                         jstring driverDir, jstring driverName,
                                                                         jstring hooksDir, jstring tempDir)
{
  const DriverParameters driver{ToString(env, driverDir), ToString(env, driverName), ToString(env, hooksDir),
                                ToString(env, tempDir)};
  return Call(
      "create", [&]() { return reinterpret_cast<jlong>(CreateContext(env, surface, driver).release()); }, jlong(0));
}

EXPORTED jstring JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_describe(JNIEnv* env, jobject /*self*/,
                                                                             jlong handle)
{
  const auto desc = Call(
      "describe", [&]() { return FromHandle(handle)->Chain->GetDescription(); }, std::string());
  return env->NewStringUTF(desc.c_str());
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_update(JNIEnv* /*env*/, jobject /*self*/, jlong handle)
{
  return Call(
      "update", [&]() { return static_cast<jint>(FromHandle(handle)->Chain->Update()); }, RESULT_ERROR);
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_setBackground(JNIEnv* env, jobject /*self*/,
                                                                               jlong handle, jobject pixels, jint width,
                                                                               jint height, jint stride)
{
  return Call(
      "setBackground",
      [&]() {
        const auto* data = static_cast<const uint8_t*>(env->GetDirectBufferAddress(pixels));
        if (!data || env->GetDirectBufferCapacity(pixels) < jlong(stride) * height || stride < width)
        {
          throw Error("Invalid background");
        }
        FromHandle(handle)->Renderer().SetBackground(data, width, height, stride);
        return jint(0);
      },
      RESULT_ERROR);
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_setAtlas(JNIEnv* env, jobject /*self*/, jlong handle,
                                                                          jobject pixels, jint width, jint height,
                                                                          jint stride)
{
  return Call(
      "setAtlas",
      [&]() {
        const auto* data = static_cast<const uint8_t*>(env->GetDirectBufferAddress(pixels));
        if (!data || env->GetDirectBufferCapacity(pixels) < jlong(stride) * height || stride < width)
        {
          throw Error("Invalid atlas");
        }
        FromHandle(handle)->Renderer().SetAtlas(data, width, height, stride);
        return jint(0);
      },
      RESULT_ERROR);
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_setTraces(JNIEnv* env, jobject /*self*/, jlong handle,
                                                                           jfloatArray traces, jint channels,
                                                                           jint width, jint height)
{
  return Call(
      "setTraces",
      [&]() {
        const auto count = std::min<jint>(channels, env->GetArrayLength(traces) / 4);
        float data[ScopeRenderer::MAX_CHANNELS * 4];
        const auto used = std::min<jint>(count, ScopeRenderer::MAX_CHANNELS);
        env->GetFloatArrayRegion(traces, 0, used * 4, data);
        FromHandle(handle)->Renderer().SetTraces(data, used, width, height);
        return jint(0);
      },
      RESULT_ERROR);
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_render(JNIEnv* env, jobject /*self*/, jlong handle,
                                                                        jshortArray samples, jint channels, jint points,
                                                                        jint gainPercent, jfloatArray shapes,
                                                                        jint shapesCount, jlong nanos)
{
  return Call(
      "render",
      [&]() {
        const auto size = env->GetArrayLength(samples);
        if (channels < 0 || points < 0 || jlong(channels) * points > size)
        {
          throw Error("Invalid samples");
        }
        const auto floats = jlong(shapesCount) * ScopeRenderer::SHAPE_FLOATS;
        if (shapesCount < 0 || shapesCount > jint(ScopeRenderer::MAX_SHAPES)
            || (shapesCount && (!shapes || floats > env->GetArrayLength(shapes))))
        {
          throw Error("Invalid shapes");
        }
        // copied before rendering: critical access to array would block garbage collector while waiting for vsync
        auto* ctx = FromHandle(handle);
        ctx->Samples.resize(std::size_t(channels) * points);
        env->GetShortArrayRegion(samples, 0, channels * points, ctx->Samples.data());
        // capacity is kept, so no allocations after the first frame with the most shapes
        ctx->Shapes.resize(std::size_t(floats));
        if (floats)
        {
          env->GetFloatArrayRegion(shapes, 0, static_cast<jsize>(floats), ctx->Shapes.data());
        }
        return static_cast<jint>(ctx->Chain->Render(ctx->Samples.data(), channels, points, gainPercent,
                                                    ctx->Shapes.data(), static_cast<uint32_t>(shapesCount), nanos));
      },
      RESULT_ERROR);
}

EXPORTED void JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_destroy(JNIEnv* /*env*/, jobject /*self*/,
                                                                         jlong handle)
{
  delete FromHandle(handle);
}

EXPORTED jlong JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_createOffscreen(JNIEnv* env, jobject /*self*/,
                                                                                  jint width, jint height,
                                                                                  jstring driverDir, jstring driverName,
                                                                                  jstring hooksDir, jstring tempDir)
{
  const DriverParameters driver{ToString(env, driverDir), ToString(env, driverName), ToString(env, hooksDir),
                                ToString(env, tempDir)};
  return Call(
      "createOffscreen",
      [&]() {
        auto ctx = std::make_unique<Context>();
        // no surface: any device with graphics queue
        auto device = std::make_unique<Device>(OpenDriver(driver), Device::Options());
        ctx->Memory = std::make_unique<Offscreen>(std::move(device), width, height);
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "Created offscreen %dx%d: %s", width, height,
                            ctx->Memory->Dev().GetDescription().c_str());
        return reinterpret_cast<jlong>(ctx.release());
      },
      jlong(0));
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_startOffscreen(JNIEnv* env, jobject /*self*/,
                                                                                jlong handle, jshortArray samples,
                                                                                jint channels, jint points,
                                                                                jint gainPercent, jfloatArray shapes,
                                                                                jint shapesCount, jlong nanos)
{
  return Call(
      "startOffscreen",
      [&]() {
        const auto size = env->GetArrayLength(samples);
        if (channels < 0 || points < 0 || jlong(channels) * points > size)
        {
          throw Error("Invalid samples");
        }
        const auto floats = jlong(shapesCount) * ScopeRenderer::SHAPE_FLOATS;
        if (shapesCount < 0 || shapesCount > jint(ScopeRenderer::MAX_SHAPES)
            || (shapesCount && (!shapes || floats > env->GetArrayLength(shapes))))
        {
          throw Error("Invalid shapes");
        }
        auto* ctx = FromHandle(handle);
        ctx->Samples.resize(std::size_t(channels) * points);
        env->GetShortArrayRegion(samples, 0, channels * points, ctx->Samples.data());
        ctx->Shapes.resize(std::size_t(floats));
        if (floats)
        {
          env->GetFloatArrayRegion(shapes, 0, static_cast<jsize>(floats), ctx->Shapes.data());
        }
        ctx->Memory->Start(ctx->Samples.data(), channels, points, gainPercent, ctx->Shapes.data(),
                           static_cast<uint32_t>(shapesCount), nanos);
        return jint(0);
      },
      RESULT_ERROR);
}

EXPORTED jint JNICALL Java_app_zxtune_ui_views_VulkanScopeNative_finishOffscreen(JNIEnv* env, jobject /*self*/,
                                                                                 jlong handle, jobject target,
                                                                                 jint offset, jint stride)
{
  return Call(
      "finishOffscreen",
      [&]() {
        auto* data = static_cast<uint8_t*>(env->GetDirectBufferAddress(target));
        if (!data || offset < 0 || stride <= 0)
        {
          throw Error("Invalid target");
        }
        FromHandle(handle)->Memory->Finish(data + offset, stride);
        return jint(0);
      },
      RESULT_ERROR);
}
