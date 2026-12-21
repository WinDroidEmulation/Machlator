package com.K1rAQu.Machlator

import android.graphics.Bitmap
import android.graphics.Canvas
import android.view.View
import java.nio.ByteBuffer

/**
 * The HUD for the video recorder: the card is a view over the game's surface, so it is not in the pictures the runtime
 * records. Here it is drawn once more, in the video's own size, and handed to the runtime, which puts it over every picture
 * (metal_runtime_recorder.inl). Comes with the HUD's update (four times a second), on the main thread.
 */
class RecordedHud {
    private var bitmap: Bitmap? = null
    private var pixels: ByteBuffer? = null
    private val canvas = Canvas()

    /** [card] as it stands over [surface] (both in the same parent) into a video of [videoW] x [videoH]; null = none. */
    fun send(card: View?, surface: View, videoW: Int, videoH: Int) {
        val shown = card != null && card.visibility == View.VISIBLE && card.alpha > 0f
        val at = if (card != null && shown) RecordedHudPlace.of(card.x - surface.x, card.y - surface.y, card.width, card.height,
            surface.width, surface.height, videoW, videoH) else null
        if (card == null || at == null) {
            MachlatorJni.nativeSetRecordingHud(null, 0, 0, 0, 0, 0)
            return
        }
        val b = bitmap?.takeIf { it.width == at.w && it.height == at.h }
            ?: Bitmap.createBitmap(at.w, at.h, Bitmap.Config.ARGB_8888).also {
                bitmap?.recycle()
                bitmap = it
            }
        b.eraseColor(0)
        canvas.setBitmap(b)
        val kept = canvas.save()
        // A view draws itself without its own opacity: the parent adds that.
        if (card.alpha < 1f) canvas.saveLayerAlpha(0f, 0f, at.w.toFloat(), at.h.toFloat(), (card.alpha * 255f + 0.5f).toInt())
        canvas.scale(at.scale, at.scale)
        card.draw(canvas)
        canvas.restoreToCount(kept)
        canvas.setBitmap(null)
        val bytes = b.rowBytes * b.height
        val p = pixels?.takeIf { it.capacity() >= bytes } ?: ByteBuffer.allocateDirect(bytes + bytes / 4).also { pixels = it }
        p.clear()
        b.copyPixelsToBuffer(p)
        MachlatorJni.nativeSetRecordingHud(p, b.rowBytes, at.x, at.y, at.w, at.h)
    }
}
