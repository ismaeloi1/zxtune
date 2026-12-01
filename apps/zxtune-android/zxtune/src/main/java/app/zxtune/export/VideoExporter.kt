/**
 * @file
 * @brief Offline rendering of track with its visualization into video file
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.content.Context
import android.net.Uri
import android.os.ParcelFileDescriptor
import app.zxtune.Logger
import app.zxtune.TimeStamp
import app.zxtune.core.Properties
import app.zxtune.playback.FileIterator
import app.zxtune.playback.service.PlaybackVisualizer
import app.zxtune.ui.OscilloscopeSettings
import app.zxtune.ui.TrackInfoLines
import app.zxtune.use
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext

private val LOG = Logger(VideoExporter::class.java.name)

/**
 * Renders track faster (or slower) than real time: video frame N shows exactly the moment of audio sample
 * N * 48000 / fps, so picture and sound are in sync whatever the encoding speed is.
 */
internal class VideoExporter(private val context: Context) {

    class Progress(val frame: Long, val frames: Long, val bytes: Long, val fps: Float)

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
            val player = module.createPlayer(JniVideoExport.SAMPLE_RATE).apply {
                position = TimeStamp.EMPTY
                setProperty(Properties.Sound.LOOPED, 0)
            }
            player.use {
                var rendered = 0L
                // index of the latest rendered sample is the heard one: no output latency
                val visualizer = PlaybackVisualizer(player, { rendered - 1 }, { "${JniVideoExport.SAMPLE_RATE}Hz" })
                val durationMs = item.duration.toMilliseconds()
                val info = FooterInfo(
                    title = item.title.ifEmpty { item.id.lastPathSegment.orEmpty() },
                    author = item.author,
                    details = runCatching { TrackInfoLines.build(context.resources, null, visualizer.getStatus()) }
                        .getOrDefault(emptyList()),
                    durationMs = durationMs,
                )
                val composer = withContext(Dispatchers.Main) {
                    FrameComposer(context, panelWidth, panelHeight, settings.parts, info, visual, showDashboard)
                }
                try {
                    val encoder = EncoderThread(context, composer.width * composer.height * 4) {
                        JniVideoExport(
                            output.detachFd(),
                            settings.container,
                            composer.width,
                            composer.height,
                            settings.fps,
                            settings.encoderParameters,
                            settings.audioBitrate,
                            info.title,
                            info.author,
                        )
                    }
                    encoder.use {
                        val fps = settings.fps
                        val frames = maxOf(1L, durationMs * fps / 1000)
                        val buffers = HashMap<Int, ShortArray>()
                        val started = System.nanoTime()
                        composer.configure(visualizer)
                        LOG.d { "Export ${composer.width}x${composer.height}@$fps, $frames frames, ${settings.encoderParameters}" }
                        for (frame in 0 until frames) {
                            currentCoroutineContext().ensureActive()
                            val samples = ((frame + 1) * JniVideoExport.SAMPLE_RATE / fps - frame * JniVideoExport.SAMPLE_RATE / fps).toInt()
                            val buffer = buffers.getOrPut(samples) { ShortArray(samples * 2) }
                            val hasMore = player.render(buffer)
                            rendered += samples
                            encoder.submit(buffer, samples) { target ->
                                composer.compose(frame * 1_000_000_000L / fps, rendered * 1000 / JniVideoExport.SAMPLE_RATE, target)
                                composer.stride
                            }
                            if (frame % PROGRESS_PERIOD == 0L || !hasMore) {
                                val elapsed = (System.nanoTime() - started) / 1e9f
                                onProgress(Progress(frame + 1, frames, encoder.size, (frame + 1) / maxOf(elapsed, 0.001f)))
                            }
                            if (!hasMore) {
                                break
                            }
                        }
                        encoder.finish().also {
                            onProgress(Progress(frames, frames, it, 0f))
                        }
                    }
                } finally {
                    withContext(Dispatchers.Main) { composer.release() }
                }
            }
        }
    }

    private companion object {
        const val PROGRESS_PERIOD = 15L
    }
}
