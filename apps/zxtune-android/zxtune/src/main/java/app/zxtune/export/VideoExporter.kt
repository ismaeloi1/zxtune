/**
 * @file
 * @brief Offline rendering of track with its visualization into video file
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.os.Process
import app.zxtune.Logger
import app.zxtune.TimeStamp
import app.zxtune.core.Module
import app.zxtune.core.Player
import app.zxtune.core.Properties
import app.zxtune.playback.FileIterator
import app.zxtune.playback.service.PlaybackVisualizer
import app.zxtune.ui.OscilloscopeSettings
import app.zxtune.ui.TrackInfoLines
import app.zxtune.use
import java.io.BufferedOutputStream
import java.io.DataOutputStream
import java.io.File
import java.io.FileOutputStream
import java.util.concurrent.Executors
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext

private val LOG = Logger(VideoExporter::class.java.name)

/**
 * Renders track faster (or slower) than real time: video frame N shows exactly the moment of audio sample
 * N * 48000 / fps, so picture and sound are in sync whatever the encoding speed is.
 * The track is split into chunks processed in parallel (own emulation, pictures and encoder instance each): a single
 * encoder doesn't keep all the cores of big.LITTLE phones busy, and the producer of pictures is a single thread too.
 */
internal class VideoExporter(private val context: Context) {

    class Progress(
        val frame: Long,
        val frames: Long,
        val bytes: Long,
        val fps: Float,
        /** Average per frame: emulation, picture composition, encoding and producer's waiting for encoder, ms */
        val emulateMs: Float = 0f,
        val composeMs: Float = 0f,
        val encodeMs: Float = 0f,
        val waitMs: Float = 0f,
        /** Picture parts: oscilloscope and the rest (dashboard, information), ms */
        val scopeMs: Float = 0f,
        val partsMs: Float = 0f,
        val isGpu: Boolean = false,
    )

    /**
     * @param panelWidth,panelHeight size of visualization area on screen
     * @param showDashboard dashboard is visible below oscilloscope
     */
    suspend fun export(
        source: Uri,
        output: ParcelFileDescriptor,
        settings: VideoExportSettings,
        panelWidth: Int,
        panelHeight: Int,
        showDashboard: Boolean,
        onProgress: (Progress) -> Unit,
    ): Long {
        val item = withContext(Dispatchers.IO) { FileIterator.create(context, source).item }
        val visual = OscilloscopeSettings.snapshot(context)
        val module = item.module
        return module.use {
            val durationMs = item.duration.toMilliseconds()
            val fps = settings.fps
            val frames = maxOf(1L, durationMs * fps / 1000)
            val info = FooterInfo(
                title = item.title.ifEmpty { item.id.lastPathSegment.orEmpty() },
                author = item.author,
                details = describe(module),
                durationMs = durationMs,
            )
            val chunks = chunksOf(frames, fps)
            val dir = File(context.cacheDir, "export-${System.nanoTime()}").apply { mkdirs() }
            val pool = Executors.newFixedThreadPool(chunks) { task ->
                Thread({
                    runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) }
                    task.run()
                }, "VideoExportChunk")
            }
            val dispatcher = pool.asCoroutineDispatcher()
            try {
                val stats = Array(chunks) { Stats() }
                val started = System.nanoTime()
                val report = {
                    onProgress(progressOf(stats, frames, started))
                }
                val geometry = coroutineScope {
                    (0 until chunks).map { idx ->
                        async(dispatcher) {
                            val range = frames * idx / chunks until frames * (idx + 1) / chunks
                            renderChunk(module, range, File(dir, "$idx"), settings, panelWidth, panelHeight, showDashboard, info, visual, stats[idx], report)
                        }
                    }.awaitAll()
                }.first()
                val audio = File(dir, "audio.pcm")
                withContext(Dispatchers.IO) {
                    audio.outputStream().use { out ->
                        for (idx in 0 until chunks) {
                            File(dir, "$idx.pcm").inputStream().use { it.copyTo(out, 1 shl 20) }
                        }
                    }
                }
                LOG.d { "Assemble $chunks chunks of ${geometry.first}x${geometry.second}@$fps" }
                withContext(Dispatchers.IO) {
                    JniVideoChunk.assemble(
                        output.detachFd(),
                        settings.container,
                        geometry.first,
                        geometry.second,
                        fps,
                        settings.audioBitrate,
                        info.title,
                        info.author,
                        Array(chunks) { File(dir, "$it.av1").absolutePath },
                        audio.absolutePath,
                    )
                }.also {
                    onProgress(Progress(frames, frames, it, 0f))
                }
            } finally {
                dispatcher.close()
                dir.deleteRecursively()
            }
        }
    }

    private fun describe(module: Module) = runCatching {
        module.createPlayer(JniVideoExport.SAMPLE_RATE).use {
            TrackInfoLines.build(context.resources, null, PlaybackVisualizer(this, { -1 }, { "${JniVideoExport.SAMPLE_RATE}Hz" }).getStatus())
        }
    }.getOrDefault(emptyList())

    // per chunk statistics, read by progress reports from any chunk's thread
    private class Stats {
        @Volatile
        var frames = 0L

        @Volatile
        var bytes = 0L

        @Volatile
        var emulateNanos = 0L

        @Volatile
        var composeNanos = 0L

        @Volatile
        var encodeNanos = 0L

        @Volatile
        var waitNanos = 0L

        @Volatile
        var scopeNanos = 0L

        @Volatile
        var partsNanos = 0L

        @Volatile
        var isGpu = false
    }

    private fun progressOf(stats: Array<Stats>, frames: Long, started: Long): Progress {
        val done = stats.sumOf { it.frames }
        val elapsed = (System.nanoTime() - started) / 1e9f

        // per frame of a chunk: stages of chunks run in parallel
        fun average(get: (Stats) -> Long) = stats.sumOf(get) / 1e6f / maxOf(done, 1)
        return Progress(
            minOf(done, frames),
            frames,
            stats.sumOf { it.bytes },
            done / maxOf(elapsed, 0.001f),
            average { it.emulateNanos },
            average { it.composeNanos },
            average { it.encodeNanos },
            average { it.waitNanos },
            average { it.scopeNanos },
            average { it.partsNanos },
            stats.any { it.isGpu },
        )
    }

    /**
     * Frames of [range], prepended by warm-up frames (scope history, automatic gain and dashboard smoothing are the same
     * as in continuous rendering), into [base].av1 (pictures) and [base].pcm (sound)
     * @return picture size
     */
    private suspend fun renderChunk(
        module: Module,
        range: LongRange,
        base: File,
        settings: VideoExportSettings,
        panelWidth: Int,
        panelHeight: Int,
        showDashboard: Boolean,
        info: FooterInfo,
        visual: OscilloscopeSettings.Snapshot,
        stats: Stats,
        report: () -> Unit,
    ): Pair<Int, Int> = module.createPlayer(JniVideoExport.SAMPLE_RATE).use {
        val player = this
        setProperty(Properties.Sound.LOOPED, 0)
        val fps = settings.fps
        var rendered = 0L
        // index of the latest rendered sample is the heard one: no output latency
        val visualizer = PlaybackVisualizer(player, { rendered - 1 }, { "${JniVideoExport.SAMPLE_RATE}Hz" })
        val firstFrame = maxOf(0L, range.first - WARMUP_FRAMES)
        rendered += seek(player, sampleOf(firstFrame, fps))
        val composer = withContext(Dispatchers.Main) {
            FrameComposer(context, panelWidth, panelHeight, settings.parts, info, visual, showDashboard)
        }
        try {
            val encoder = EncoderThread(context, composer.width * composer.height * 4) {
                JniVideoChunk("$base.av1", composer.width, composer.height, fps, settings.encoderParameters)
            }
            encoder.use {
                DataOutputStream(BufferedOutputStream(FileOutputStream("$base.pcm"), 1 shl 18)).use { pcm ->
                    val buffers = HashMap<Int, ShortArray>()
                    var bytes = ByteArray(0)
                    composer.configure(visualizer)
                    for (frame in firstFrame..range.last) {
                        currentCoroutineContext().ensureActive()
                        val samples = (sampleOf(frame + 1, fps) - sampleOf(frame, fps)).toInt()
                        val buffer = buffers.getOrPut(samples) { ShortArray(samples * 2) }
                        val emulateStart = System.nanoTime()
                        val hasMore = player.render(buffer)
                        stats.emulateNanos += System.nanoTime() - emulateStart
                        rendered += samples
                        val nanos = frame * 1_000_000_000L / fps
                        val positionMs = sampleOf(frame + 1, fps) * 1000 / JniVideoExport.SAMPLE_RATE
                        if (frame < range.first) {
                            composer.compose(nanos, positionMs)
                            continue
                        }
                        if (bytes.size < samples * 4) {
                            bytes = ByteArray(samples * 4)
                        }
                        for (idx in 0 until samples * 2) {
                            val v = buffer[idx].toInt()
                            bytes[idx * 2] = v.toByte()
                            bytes[idx * 2 + 1] = (v shr 8).toByte()
                        }
                        pcm.write(bytes, 0, samples * 4)
                        encoder.submit(buffer, 0) { target ->
                            val composeStart = System.nanoTime()
                            composer.compose(nanos, positionMs, target)
                            stats.composeNanos += System.nanoTime() - composeStart
                            composer.stride
                        }
                        stats.frames++
                        stats.bytes = encoder.size
                        stats.encodeNanos = encoder.encodeNanos
                        stats.waitNanos = encoder.waitNanos
                        stats.scopeNanos = composer.scopeNanos
                        stats.partsNanos = composer.dashboardNanos
                        stats.isGpu = composer.isHardware
                        if (stats.frames % PROGRESS_PERIOD == 0L) {
                            report()
                        }
                        if (!hasMore) {
                            break
                        }
                    }
                }
                encoder.finish()
            }
            composer.width to composer.height
        } finally {
            withContext(Dispatchers.Main) { composer.release() }
        }
    }

    /**
     * Positions player exactly at [sample]: seek is rounded to module's frames, so the rest is rendered
     * @return rendered samples count
     */
    private fun seek(player: Player, sample: Long): Long {
        if (sample == 0L) {
            return 0
        }
        val micros = sample * 1_000_000 / JniVideoExport.SAMPLE_RATE
        // a bit earlier, then rendered up to exact sample
        player.position = TimeStamp.fromMicroseconds(maxOf(0, micros - SEEK_MARGIN_US))
        val actual = player.position.toMicroseconds() * JniVideoExport.SAMPLE_RATE / 1_000_000
        var rest = maxOf(0L, sample - actual)
        val skipped = rest
        val buffer = ShortArray(JniVideoExport.SAMPLE_RATE / 10 * 2)
        while (rest > 0) {
            val todo = minOf(rest, (buffer.size / 2).toLong()).toInt()
            val chunk = if (todo * 2 == buffer.size) buffer else ShortArray(todo * 2)
            player.render(chunk)
            rest -= todo
        }
        return skipped
    }

    private companion object {
        const val PROGRESS_PERIOD = 15L

        // pictures depend on history: scope triggering, automatic gain, dashboard smoothing
        const val WARMUP_FRAMES = 30L
        const val SEEK_MARGIN_US = 200_000L

        // each chunk has own encoder: two of them keep 8 cores busy, more require too much memory
        const val MAX_CHUNKS = 2

        // chunk shorter than this has noticeable warm-up and assembly overhead
        const val MIN_CHUNK_SECONDS = 10

        fun chunksOf(frames: Long, fps: Int) = (frames / (fps * MIN_CHUNK_SECONDS)).toInt().coerceIn(1, MAX_CHUNKS)

        fun sampleOf(frame: Long, fps: Int) = frame * JniVideoExport.SAMPLE_RATE / fps
    }
}
