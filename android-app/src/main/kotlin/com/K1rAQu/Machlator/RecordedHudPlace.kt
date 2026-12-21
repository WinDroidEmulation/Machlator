package com.K1rAQu.Machlator

/** Where the card goes in the video: [w] x [h] at ([x], [y]), drawn [scale] times its size on the screen. */
data class RecordedHudPlace(val x: Int, val y: Int, val w: Int, val h: Int, val scale: Float) {
    companion object {
        /**
         * The card at ([cx], [cy]) of the game's surface, [cw] x [ch]. The whole card is in the video also where it stands
         * beside the picture on the screen (a 16:9 picture on a longer phone). Null: nothing to draw.
         */
        fun of(cx: Float, cy: Float, cw: Int, ch: Int, surfaceW: Int, surfaceH: Int, videoW: Int, videoH: Int): RecordedHudPlace? {
            if (cw <= 0 || ch <= 0 || surfaceW <= 0 || surfaceH <= 0 || videoW <= 0 || videoH <= 0) return null
            val picture = minOf(videoW.toFloat() / surfaceW, videoH.toFloat() / surfaceH)
            val scale = minOf(picture, videoW.toFloat() / cw, videoH.toFloat() / ch)
            val w = kotlin.math.ceil(cw * scale - 0.001f).toInt().coerceIn(1, videoW)
            val h = kotlin.math.ceil(ch * scale - 0.001f).toInt().coerceIn(1, videoH)
            val left = (videoW - surfaceW * picture) / 2f + cx * picture
            val top = (videoH - surfaceH * picture) / 2f + cy * picture
            return RecordedHudPlace(Math.round(left).coerceIn(0, videoW - w), Math.round(top).coerceIn(0, videoH - h), w, h, scale)
        }
    }
}
