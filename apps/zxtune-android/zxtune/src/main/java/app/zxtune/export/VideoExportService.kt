/**
 * @file
 * @brief Foreground service exporting video, see [VideoExporter]
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.app.Notification
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.Build
import android.os.Process
import android.provider.DocumentsContract
import android.view.ContextThemeWrapper
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.LifecycleService
import androidx.lifecycle.lifecycleScope
import app.zxtune.Logger
import app.zxtune.R
import app.zxtune.device.ui.Notifications
import app.zxtune.utils.getParcelableExtraCompat
import java.util.concurrent.Executors
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

private val LOG = Logger(VideoExportService::class.java.name)

class VideoExportService : LifecycleService() {

    private var job: Job? = null
    private var output: Uri? = null
    private lateinit var notification: Notifications.Controller

    override fun onCreate() {
        super.onCreate()
        notification = Notifications.createForService(this, R.drawable.ic_stat_notify_video)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        super.onStartCommand(intent, flags, startId)
        when (intent?.action) {
            ACTION_CANCEL -> job?.cancel()

            ACTION_EXPORT -> if (job?.isActive != true) {
                start(intent)
            }
        }
        if (job?.isActive != true) {
            stopSelf(startId)
        }
        return START_NOT_STICKY
    }

    private fun start(intent: Intent) {
        val source = intent.getParcelableExtraCompat<Uri>(EXTRA_SOURCE) ?: return
        val target = intent.getParcelableExtraCompat<Uri>(EXTRA_OUTPUT) ?: return
        val settings = VideoExportSettings.load(getSharedPreferences(PREFS, MODE_PRIVATE))
        val width = intent.getIntExtra(EXTRA_WIDTH, DEFAULT_WIDTH)
        val height = intent.getIntExtra(EXTRA_HEIGHT, DEFAULT_HEIGHT)
        val showDashboard = intent.getBooleanExtra(EXTRA_DASHBOARD, true)
        output = target
        notification.builder
            .setContentTitle(getString(R.string.video_export_running))
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setProgress(0, 0, true)
            .clearActions()
            .addAction(0, getString(android.R.string.cancel), cancelIntent())
        if (Build.VERSION.SDK_INT >= 29) {
            startForeground(NOTIFICATION_ID, notification.builder.build(), foregroundType())
        } else {
            startForeground(NOTIFICATION_ID, notification.builder.build())
        }
        job = lifecycleScope.launch {
            val result = runCatching { runExport(source, target, settings, width, height, showDashboard) }
            onFinished(result, target)
        }
    }

    private suspend fun runExport(
        source: Uri,
        target: Uri,
        settings: VideoExportSettings,
        width: Int,
        height: Int,
        showDashboard: Boolean,
    ): Long {
        // own thread with raised priority: shared pools must not be affected
        val executor = Executors.newSingleThreadExecutor { task ->
            Thread({
                runCatching { Process.setThreadPriority(Process.THREAD_PRIORITY_DISPLAY) }
                task.run()
            }, "VideoExport")
        }
        val dispatcher = executor.asCoroutineDispatcher()
        try {
            return withContext(dispatcher) {
                val ctx = ContextThemeWrapper(applicationContext, R.style.CustomTheme)
                val fd = contentResolver.openFileDescriptor(target, "rw") ?: error("Failed to open output")
                try {
                    VideoExporter(ctx).export(source, fd, settings, width, height, showDashboard) { onProgress(it) }
                } finally {
                    fd.close()
                }
            }
        } finally {
            dispatcher.close()
        }
    }

    private suspend fun onFinished(result: Result<Long>, target: Uri) {
        ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
        val error = result.exceptionOrNull()
        if (error == null) {
            LOG.d { "Exported ${result.getOrNull()} bytes to $target" }
            finished(getString(R.string.video_export_done), target)
        } else {
            LOG.w(error) { "Video export failed" }
            withContext(Dispatchers.IO) {
                runCatching { DocumentsContract.deleteDocument(contentResolver, target) }
            }
            if (error !is CancellationException) {
                finished(getString(R.string.video_export_failed, error.message ?: error.javaClass.simpleName), null)
            }
        }
        stopSelf()
    }

    private var lastPercent = -1

    private fun onProgress(progress: VideoExporter.Progress) {
        val percent = (progress.frame * 100 / maxOf(progress.frames, 1)).toInt()
        if (percent == lastPercent) {
            return
        }
        lastPercent = percent
        val text = getString(
            R.string.video_export_progress,
            percent,
            progress.fps,
            progress.bytes / (1024f * 1024f),
        )
        // where the time goes: the slowest stage limits the speed
        val stages = getString(
            R.string.video_export_stages,
            progress.emulateMs,
            progress.composeMs,
            progress.encodeMs,
            progress.waitMs,
            progress.scopeMs,
            progress.partsMs,
            if (progress.isGpu) "Vulkan" else "CPU",
        )
        LOG.d { "$text $stages" }
        notification.builder.setProgress(100, percent, false).setContentText(text)
            .setStyle(NotificationCompat.BigTextStyle().bigText("$text\n$stages"))
        runCatching { notification.show() }
    }

    private fun finished(text: String, target: Uri?) {
        val builder = NotificationCompat.Builder(this, Notifications.EVENTS_CHANNEL_ID)
            .setSmallIcon(R.drawable.ic_stat_notify_video)
            .setColor(ContextCompat.getColor(this, R.color.lhuna_accent))
            .setContentTitle(text)
            .setAutoCancel(true)
        target?.let {
            val view = Intent(Intent.ACTION_VIEW).setDataAndType(it, contentResolver.getType(it))
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
            builder.setContentIntent(PendingIntent.getActivity(this, 0, view, PendingIntent.FLAG_IMMUTABLE))
        }
        runCatching { postNotification(builder.build()) }
    }

    @android.annotation.SuppressLint("MissingPermission")
    private fun postNotification(n: Notification) = NotificationManagerCompat.from(this).notify(DONE_NOTIFICATION_ID, n)

    private fun cancelIntent() = PendingIntent.getService(
        this,
        0,
        Intent(this, VideoExportService::class.java).setAction(ACTION_CANCEL),
        PendingIntent.FLAG_IMMUTABLE,
    )

    @androidx.annotation.RequiresApi(29)
    private fun foregroundType() = when {
        Build.VERSION.SDK_INT >= 35 -> ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROCESSING
        else -> ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC
    }

    companion object {
        const val PREFS = "video_export"
        private const val ACTION_EXPORT = "app.zxtune.export.EXPORT"
        private const val ACTION_CANCEL = "app.zxtune.export.CANCEL"
        private const val EXTRA_SOURCE = "source"
        private const val EXTRA_OUTPUT = "output"
        private const val EXTRA_WIDTH = "width"
        private const val EXTRA_HEIGHT = "height"
        private const val EXTRA_DASHBOARD = "dashboard"
        private const val NOTIFICATION_ID = 0x564558
        private const val DONE_NOTIFICATION_ID = 0x564559
        private const val DEFAULT_WIDTH = 1080
        private const val DEFAULT_HEIGHT = 1350

        fun start(ctx: Context, source: Uri, output: Uri, width: Int, height: Int, showDashboard: Boolean) {
            val intent = Intent(ctx, VideoExportService::class.java)
                .setAction(ACTION_EXPORT)
                .putExtra(EXTRA_SOURCE, source)
                .putExtra(EXTRA_OUTPUT, output)
                .putExtra(EXTRA_WIDTH, width)
                .putExtra(EXTRA_HEIGHT, height)
                .putExtra(EXTRA_DASHBOARD, showDashboard)
            ContextCompat.startForegroundService(ctx, intent)
        }
    }
}
