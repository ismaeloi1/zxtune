/**
 * @file
 * @brief Oscilloscope data pump shared by rendering backends
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.os.HandlerThread
import android.os.Process
import android.view.Choreographer
import app.zxtune.Logger
import app.zxtune.playback.FrameResult
import app.zxtune.playback.Visualizer
import app.zxtune.playback.VoicesLayout
import kotlin.math.roundToInt

private val LOG = Logger("ScopeFeed")

/**
 * Requests waveforms on own thread paced by vsync (no binder calls on UI thread) and limits frame rate.
 * Each vsync is presented: comparing frames for identical data saved nothing measurable (triggered waves of playing
 * voices differ at each frame, and the feed is idle while paused anyway, see [ScopeActivity]).
 * Dashboard gauges of the same moment are requested by the same call, see [gauges]. Chips gauges are requested for
 * filter response as well (see [showFilter]), even if dashboard is hidden.
 */
internal class ScopeFeed(context: android.content.Context, private val sink: Sink) {

    /**
     * Called on feed thread with new data, frame is valid only during the call
     */
    fun interface Sink {
        /**
         * @return false if frame was not displayed, so the same data should be passed again
         */
        fun onFrame(frame: Frame): Boolean
    }

    class Frame {
        val samples = ShortArray(MAX_CHANNELS * ScopeGrid.MAX_POINTS)
        var channels = 0
        var points = 0
        var grid: ScopeGrid? = null

        /** Incremented on grid or view size change, so static data should be updated */
        var generation = 0
        var width = 1
        var height = 1

        /** Filter response instead of waveforms, see [showFilter] */
        var isFilter = false

        /** Gauges of the same moment, valid only during [Sink.onFrame] */
        var gauges = EMPTY
        var gaugesCount = 0
        var voicesLayout = VoicesLayout.MASTER

        /** Emulation status, requested for filter response only */
        var status = ""

        /** Continuous animation, else single picture (e.g. paused) */
        var isLive = true
        var nanos = 0L
    }

    val stats = ScopeStats()

    @Volatile
    var source: Visualizer? = null
        set(value) {
            field = value
            forceUpdate = true
        }

    @Volatile
    var windowMs = OscilloscopeView.DEFAULT_WINDOW_MS

    /**
     * Receiver of dashboard gauges, if any
     */
    @Volatile
    var gauges: GaugesExchange? = null

    /**
     * Frames per second limit, 0 for display refresh rate
     */
    @Volatile
    var maxFps = 0

    /**
     * Filter response is requested instead of waveforms, displayed if source supports it (see [onFilterSupport])
     */
    @Volatile
    var showFilter = false
        set(value) {
            field = value
            forceUpdate = true
        }

    /**
     * Called on feed thread when support of filter response is changed (chips with registers state are played)
     */
    @Volatile
    var onFilterSupport: ((Boolean) -> Unit)? = null

    private var isFilterSupported = false
    private var ownGauges = EMPTY
    private var status = ""
    private var statusSource: Visualizer? = null
    private var statusTime = 0L

    @Volatile
    private var forceUpdate = true

    @Volatile
    private var width = 0

    @Volatile
    private var height = 0

    private var current = Frame()
    private var previous = Frame()
    private var layoutSource: Visualizer? = null
    private var layoutId = -1
    private var voicesLayout = VoicesLayout.MASTER
    private var lastFrameTime = 0L
    private var lastVsyncTime = 0L
    private var vsyncPeriod = FramePacing.DEFAULT_VSYNC_NS
    private var vsyncMeasured = false
    private var vsyncWindowMin = Long.MAX_VALUE
    private var vsyncWindowSize = 0
    private var framePeriods = 1
    private var isRunning = false

    // frames are requested by video export, not by vsync
    private var manualNanos = -1L
    private val hint = WorkHint(context)

    /**
     * Expected interval between frames, for performance hints
     */
    @Volatile
    var targetNanos = FramePacing.DEFAULT_VSYNC_NS
        private set

    private val thread = sharedThread
    private val handler = android.os.Handler(thread.looper)

    // Choreographer is per-thread, so vsync callbacks come to feed's thread
    private val choreographer by lazy { Choreographer.getInstance() }

    private val frameCallback = object : Choreographer.FrameCallback {
        override fun doFrame(frameTimeNanos: Long) {
            if (!isRunning) {
                return
            }
            choreographer.postFrameCallback(this)
            stats.vsync()
            trackVsync(frameTimeNanos)
            if (isThrottled(frameTimeNanos)) {
                return
            }
            val start = System.nanoTime()
            update()
            hint.report(targetNanos, System.nanoTime() - start)
        }
    }

    fun setSize(w: Int, h: Int) {
        width = w
        height = h
        forceUpdate = true
    }

    fun setRunning(running: Boolean) = handler.post {
        if (running != isRunning) {
            LOG.d { "running=$running" }
            isRunning = running
            if (running) {
                lastFrameTime = 0
                choreographer.postFrameCallback(frameCallback)
            } else {
                choreographer.removeFrameCallback(frameCallback)
                hint.release()
                lastVsyncTime = 0
                // mode may be changed while stopped
                vsyncMeasured = false
                vsyncWindowMin = Long.MAX_VALUE
                vsyncWindowSize = 0
            }
        }
    }

    /**
     * Run [action] on feed thread and wait for completion (e.g. to release surface synchronously)
     */
    fun runSync(action: () -> Unit) {
        if (Thread.currentThread() === thread) {
            action()
            return
        }
        val latch = java.util.concurrent.CountDownLatch(1)
        handler.post {
            try {
                action()
            } finally {
                latch.countDown()
            }
        }
        latch.await()
    }

    fun post(action: () -> Unit) = handler.post(action)

    /**
     * Synchronous frame update on caller's thread for offline rendering (video export)
     * @param nanos time of the frame, animations of persistence are timed by it
     */
    fun step(nanos: Long) {
        manualNanos = nanos
        update()
    }

    /**
     * Single frame update, e.g. picture for paused playback
     */
    fun updateOnce() = handler.post {
        if (!isRunning) {
            update()
        }
    }

    // refresh rate may change at any moment (e.g. by power saving or adaptive refresh rate, 60..165Hz)
    private fun trackVsync(frameTimeNanos: Long) {
        if (lastVsyncTime != 0L) {
            // minimal interval among several ones, so skipped vsyncs are ignored
            val interval = frameTimeNanos - lastVsyncTime
            if (interval in MIN_VSYNC_NS..MAX_VSYNC_NS) {
                vsyncWindowMin = minOf(vsyncWindowMin, interval)
                // the first one is used at once, else limit is applied by default 60Hz period for a while
                if (!vsyncMeasured) {
                    vsyncPeriod = interval
                    vsyncMeasured = true
                }
            }
            if (++vsyncWindowSize == VSYNC_WINDOW && vsyncWindowMin != Long.MAX_VALUE) {
                vsyncPeriod = vsyncWindowMin
                vsyncWindowMin = Long.MAX_VALUE
                vsyncWindowSize = 0
            }
        }
        lastVsyncTime = frameTimeNanos
        framePeriods = FramePacing.periodsNotExceeding(vsyncPeriod, maxFps)
        targetNanos = framePeriods * vsyncPeriod
    }

    // presented each [framePeriods] vsyncs, half of period is allowed for timestamps jitter
    private fun isThrottled(frameTimeNanos: Long): Boolean {
        if (framePeriods <= 1 || lastFrameTime == 0L) {
            lastFrameTime = frameTimeNanos
            return false
        }
        if (frameTimeNanos - lastFrameTime < FramePacing.minInterval(vsyncPeriod, framePeriods)) {
            return true
        }
        lastFrameTime = frameTimeNanos
        return false
    }

    private fun update() {
        val src = source ?: return
        val w = width
        val h = height
        if (w <= 0 || h <= 0) {
            return
        }
        val frame = previous
        val force = forceUpdate
        forceUpdate = false
        val points = current.grid?.points(w) ?: ScopeGrid.MAX_POINTS
        val exchange = gauges?.takeIf { it.isEnabled }
        val gaugesLayout = voicesLayout
        val isFilter = showFilter && isFilterSupported && src === layoutSource
        val gaugesKind = if (exchange != null || isFilter) GaugesExchange.kindOf(gaugesLayout) else FrameResult.GAUGES_NONE
        val gaugesBuffer = when {
            gaugesKind == FrameResult.GAUGES_NONE -> EMPTY

            exchange != null -> exchange.buffer(gaugesKind, gaugesLayout)

            else -> ownGauges.takeIf { it.size == GaugesExchange.sizeOf(gaugesKind, gaugesLayout) }
                ?: ByteArray(GaugesExchange.sizeOf(gaugesKind, gaugesLayout)).also { ownGauges = it }
        }
        val waveWindowMs = exchange?.waveWindowMs ?: FILTER_WAVE_WINDOW_MS
        if (isFilter) {
            updateStatus(src)
        }
        val dataStart = System.nanoTime()
        val result = try {
            FrameResult(
                src.getFrame(frame.samples, points, windowMs, gaugesBuffer, gaugesKind, waveWindowMs)
            )
        } catch (e: Exception) {
            LOG.w(e) { "Failed to get scope data" }
            return
        }
        stats.data(System.nanoTime() - dataStart)
        val layout = result.scope
        val channels = layout.channels.coerceAtMost(MAX_CHANNELS)
        frame.channels = channels
        frame.points = points
        frame.width = w
        frame.height = h
        frame.generation = current.generation
        frame.grid = current.grid
        frame.gauges = gaugesBuffer
        frame.gaugesCount = 0
        frame.status = status
        frame.isLive = isRunning || manualNanos >= 0
        frame.nanos = if (manualNanos >= 0) manualNanos else dataStart
        if (channels == 0) {
            return
        }
        if (src !== layoutSource || layout.id != layoutId) {
            voicesLayout = try {
                VoicesLayout.parse(src.getLayout())
            } catch (e: Exception) {
                LOG.w(e) { "Failed to get voices layout" }
                return
            }
            layoutSource = src
            layoutId = layout.id
            frame.grid = null
            updateFilterSupport(voicesLayout.hasRegisters)
        } else {
            // gauges of another layout are dropped, the next frame has them right
            exchange?.publish(gaugesKind, result.gauges, gaugesLayout)
            if (gaugesKind == FrameResult.GAUGES_CHIPS) {
                frame.gaugesCount = result.gauges
            }
        }
        frame.voicesLayout = voicesLayout
        frame.isFilter = showFilter && isFilterSupported
        if (frame.isFilter != current.isFilter) {
            frame.grid = null
        }
        if (frame.grid?.channels != channels || w != current.width || h != current.height || force) {
            frame.grid = frame.grid?.takeIf { it.channels == channels } ?: ScopeGrid.of(voicesLayout, channels)
            frame.generation = current.generation + 1
        }
        if (sink.onFrame(frame)) {
            previous = current
            current = frame
        }
    }

    private fun updateFilterSupport(supported: Boolean) {
        if (supported != isFilterSupported) {
            LOG.d { "filter=$supported" }
            isFilterSupported = supported
            onFilterSupport?.invoke(supported)
        }
    }

    // chip model and clock are changed only with tune, so rarely requested text is enough
    private fun updateStatus(src: Visualizer) {
        val now = System.nanoTime()
        if (src !== statusSource || now - statusTime > STATUS_PERIOD_NS) {
            statusSource = src
            statusTime = now
            status = try {
                src.getStatus()
            } catch (e: Exception) {
                LOG.w(e) { "Failed to get status" }
                ""
            }
        }
    }

    companion object {
        // see Sound::ScopeDetails::MAX_VOICES
        const val MAX_CHANNELS = 64
        private val EMPTY = ByteArray(0)
        private const val STATUS_PERIOD_NS = 1_000_000_000L

        // only registers snapshot is used if dashboard is not displayed
        private const val FILTER_WAVE_WINDOW_MS = 10

        // Single thread for all the views (usually only one is visible), so nothing to release
        private val sharedThread by lazy {
            HandlerThread("ScopeFeed", Process.THREAD_PRIORITY_DISPLAY).apply { start() }
        }

        // 250Hz
        private const val MIN_VSYNC_NS = 4_000_000L

        // 20Hz, longer ones are skipped frames
        private const val MAX_VSYNC_NS = 50_000_000L
        private const val VSYNC_WINDOW = 32
    }
}

/**
 * Rendering statistics, presented frames only
 */
internal class ScopeStats {
    private var frames = 0
    private var framesStart = 0L
    private var drawNanos = 0L
    private var dataNanos = 0L
    private var dataCalls = 0
    private var maxDataNanos = 0L
    private var vsyncs = 0
    private var maxDrawNanos = 0L
    private var maxIntervalNanos = 0L
    private var lastFrameStart = 0L

    @Volatile
    var text = ""
        private set

    @Synchronized
    fun data(nanos: Long) {
        dataNanos += nanos
        maxDataNanos = maxOf(maxDataNanos, nanos)
        ++dataCalls
    }

    // callbacks of feed's thread, less than display refresh rate if it's busy or delayed
    @Synchronized
    fun vsync() {
        ++vsyncs
    }

    @Synchronized
    fun frame(backend: String, start: Long, end: Long) {
        if (lastFrameStart != 0L) {
            maxIntervalNanos = maxOf(maxIntervalNanos, start - lastFrameStart)
        }
        lastFrameStart = start
        if (framesStart == 0L) {
            framesStart = start
        }
        ++frames
        drawNanos += end - start
        maxDrawNanos = maxOf(maxDrawNanos, end - start)
        val period = end - framesStart
        if (period >= STATS_PERIOD_NS) {
            val fps = frames * 1e9 / period
            text = String.format(
                java.util.Locale.US,
                "%s: %.1f fps (%d vsync), frame %.2f ms (max %.1f), draw %.2f ms (max %.1f), data %.2f ms (max %.1f)",
                backend,
                fps,
                (vsyncs * 1e9 / period).roundToInt(),
                1000 / fps,
                maxIntervalNanos / 1e6,
                drawNanos / 1e6 / frames,
                maxDrawNanos / 1e6,
                dataNanos / 1e6 / maxOf(dataCalls, 1),
                maxDataNanos / 1e6
            )
            frames = 0
            framesStart = 0
            drawNanos = 0
            dataNanos = 0
            dataCalls = 0
            maxDataNanos = 0
            vsyncs = 0
            maxDrawNanos = 0
            maxIntervalNanos = 0
        }
    }

    private companion object {
        const val STATS_PERIOD_NS = 1_000_000_000L
    }
}
