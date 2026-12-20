package com.K1rAQu.Machlator

import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

/** The names of recorded videos (GameRecorder); no Android here, tested on a PC. */
object RecordNames {
    private val STAMP = DateTimeFormatter.ofPattern("yyyy-MM-dd_HH-mm-ss")

    /** "No Man's Sky 2026-12-19_23-59-01.mp4": the game's name without what a file name cannot hold. */
    fun file(game: String, at: LocalDateTime): String {
        val name = game.map { if (it < ' ' || it in "\\/:*?\"<>|") ' ' else it }.joinToString("").replace(Regex(" +"), " ")
            .trim(' ', '.').take(60).trim().ifEmpty { "Machlator" }
        return "$name ${STAMP.format(at)}.mp4"
    }
}
