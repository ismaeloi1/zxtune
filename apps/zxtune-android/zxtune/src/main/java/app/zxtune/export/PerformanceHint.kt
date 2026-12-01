/**
 * @file
 * @brief Android Dynamic Performance Framework hints for export threads
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.export

import android.content.Context
import android.os.Build
import android.os.PerformanceHintManager
import androidx.annotation.RequiresApi

/**
 * Offline export has no deadline, but it should run as fast as possible: work durations above tiny target tell the
 * scheduler to raise frequencies and to keep threads on big cores (API 31+, no-op elsewhere).
 */
internal class PerformanceHint private constructor(private val session: Any?) : AutoCloseable {

    fun report(nanos: Long) {
        if (Build.VERSION.SDK_INT >= 31) {
            runCatching { (session as? PerformanceHintManager.Session)?.reportActualWorkDuration(maxOf(nanos, 1)) }
        }
    }

    override fun close() {
        if (Build.VERSION.SDK_INT >= 31) {
            runCatching { (session as? PerformanceHintManager.Session)?.close() }
        }
    }

    companion object {
        // shorter than any real frame, so the hint always asks for more performance
        private const val TARGET_NANOS = 4_000_000L

        fun create(ctx: Context, tids: IntArray) = PerformanceHint(
            if (Build.VERSION.SDK_INT >= 31) createSession(ctx, tids) else null
        )

        @RequiresApi(31)
        private fun createSession(ctx: Context, tids: IntArray) = runCatching {
            ctx.getSystemService(PerformanceHintManager::class.java)?.createHintSession(tids, TARGET_NANOS)
        }.getOrNull()
    }
}
