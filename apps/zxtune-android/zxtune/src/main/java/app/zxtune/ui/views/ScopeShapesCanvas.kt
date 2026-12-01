/**
 * @file
 * @brief Canvas drawing of oscilloscope shapes
 * @author vitamin.caig@gmail.com
 */
package app.zxtune.ui.views

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Path
import android.graphics.Rect
import android.graphics.RectF
import android.graphics.Shader

/**
 * Software counterpart of GPU backends' shapes (see [ScopeShapes]): video export and render tests
 */
internal object ScopeShapesCanvas {
    fun draw(canvas: Canvas, shapes: ScopeShapes, atlas: Bitmap) {
        val paint = Paint(Paint.ANTI_ALIAS_FLAG)
        val d = shapes.data
        for (idx in 0 until shapes.count) {
            val b = idx * ScopeShapes.FLOATS
            paint.reset()
            paint.isAntiAlias = true
            paint.color = Color.argb((d[b + 15] * 255).toInt(), (d[b + 12] * 255).toInt(), (d[b + 13] * 255).toInt(), (d[b + 14] * 255).toInt())
            when (d[b]) {
                ScopeShapes.SEGMENT -> {
                    paint.strokeWidth = d[b + 1] * 2
                    paint.strokeCap = Paint.Cap.ROUND
                    canvas.drawLine(d[b + 4], d[b + 5], d[b + 6], d[b + 7], paint)
                }

                ScopeShapes.CIRCLE -> {
                    val stroke = d[b + 2]
                    if (stroke > 0) {
                        paint.style = Paint.Style.STROKE
                        paint.strokeWidth = stroke
                        canvas.drawCircle(d[b + 4], d[b + 5], d[b + 1] - stroke / 2, paint)
                    } else {
                        canvas.drawCircle(d[b + 4], d[b + 5], d[b + 1], paint)
                    }
                }

                ScopeShapes.GLYPH -> {
                    val src = Rect(
                        (d[b + 8] * atlas.width).toInt(),
                        (d[b + 9] * atlas.height).toInt(),
                        (d[b + 10] * atlas.width + 0.5f).toInt(),
                        (d[b + 11] * atlas.height + 0.5f).toInt()
                    )
                    canvas.drawBitmap(atlas, src, RectF(d[b + 4], d[b + 5], d[b + 6], d[b + 7]), paint)
                }

                else -> {
                    val path = Path().apply {
                        moveTo(d[b + 4], d[b + 5])
                        lineTo(d[b + 6], d[b + 7])
                        lineTo(d[b + 6], d[b + 9])
                        lineTo(d[b + 4], d[b + 8])
                        close()
                    }
                    val top = minOf(d[b + 5], d[b + 7])
                    val bottom = maxOf(d[b + 8], d[b + 9])
                    val color = paint.color
                    val bottomColor = Color.argb((Color.alpha(color) * d[b + 2]).toInt(), Color.red(color), Color.green(color), Color.blue(color))
                    paint.isAntiAlias = false
                    paint.shader = LinearGradient(0f, top, 0f, maxOf(bottom, top + 1), color, bottomColor, Shader.TileMode.CLAMP)
                    canvas.drawPath(path, paint)
                }
            }
        }
    }
}
