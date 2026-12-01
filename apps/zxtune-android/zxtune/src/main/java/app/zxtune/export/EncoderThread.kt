/**
 * @file
 * @brief Encoding on own thread, in parallel with emulation and pictures composition
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.os.Process
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit

/**
 * Pictures are composed while previous ones are converted and passed to encoder, so neither side waits for the
 * other. Encoder is created on this thread: worker threads of SVT-AV1 inherit its raised priority.
 */
internal class EncoderThread(
    private val context: android.content.Context,
    pictureSize: Int,
    private val create: () -> FrameSink,
) : AutoCloseable {

    private class Job(val pixels: ByteBuffer) {
        var stride = 0
        var audio = ShortArray(0)
        var samples = 0
    }

    private val free = ArrayBlockingQueue<Job>(BUFFERS)
    private val pending = ArrayBlockingQueue<Job>(BUFFERS)
    private val finish = Job(ByteBuffer.allocate(0))

    @Volatile
    private var error: Throwable? = null

    @Volatile
    var size = 0L
        private set

    @Volatile
    private var result = -1L

    /** Total time spent by encoder (conversion and encoding calls), ns */
    @Volatile
    var encodeNanos = 0L
        private set

    /** Total time producer waited for encoder, ns */
    var waitNanos = 0L
        private set

    // composing thread is the caller's one
    private val producerTid = Process.myTid()
    private val thread = Thread(::run, "VideoEncoder").apply { start() }

    init {
        repeat(BUFFERS) {
            free.put(Job(ByteBuffer.allocateDirect(pictureSize).order(ByteOrder.nativeOrder())))
        }
    }

    /**
     * @param fill puts picture into supplied buffer and returns its stride
     */
    fun submit(audio: ShortArray, samples: Int, fill: (ByteBuffer) -> Int) {
        val job = takeFree()
        if (job.audio.size < samples * 2) {
            job.audio = ShortArray(samples * 2)
        }
        audio.copyInto(job.audio, 0, 0, samples * 2)
        job.samples = samples
        job.pixels.rewind()
        job.stride = fill(job.pixels)
        job.pixels.rewind()
        pending.put(job)
    }

    /** @return final file size */
    fun finish(): Long {
        pending.put(finish)
        thread.join()
        error?.let { throw it }
        return result
    }

    override fun close() {
        if (thread.isAlive) {
            thread.interrupt()
            thread.join()
        }
    }

    private fun takeFree(): Job {
        free.poll()?.let { return it }
        val start = System.nanoTime()
        try {
            return waitFree()
        } finally {
            waitNanos += System.nanoTime() - start
        }
    }

    private fun waitFree(): Job {
        while (true) {
            error?.let { throw it }
            free.poll(100, TimeUnit.MILLISECONDS)?.let { return it }
        }
    }

    private fun run() {
        // display priority as render threads: big cores on most of schedulers, still below audio
        runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) }
        try {
            val before = threadIds()
            create().use { encoder ->
                // workers of SVT-AV1 do most of the work: they are hinted together with producer and this thread
                val workers = threadIds() - before
                val tids = (workers + producerTid + Process.myTid()).toIntArray()
                PerformanceHint.create(context, tids).use { hint ->
                    while (true) {
                        val job = pending.take()
                        if (job === finish) {
                            result = encoder.finish()
                            break
                        }
                        val start = System.nanoTime()
                        if (job.samples > 0) {
                            encoder.addAudio(job.audio, job.samples)
                        }
                        encoder.addFrame(job.pixels, job.stride)
                        size = encoder.size
                        free.put(job)
                        val spent = System.nanoTime() - start
                        encodeNanos += spent
                        hint.report(spent)
                    }
                }
            }
        } catch (e: InterruptedException) {
            error = e
        } catch (e: Throwable) {
            error = e
        }
    }

    private fun threadIds() = runCatching {
        java.io.File("/proc/self/task").list()?.mapNotNull { it.toIntOrNull() }?.toSet()
    }.getOrNull().orEmpty()

    private companion object {
        // one composed, one queued, one being encoded
        const val BUFFERS = 3
    }
}
