package com.K1rAQu.Machlator

/**
 * What the launcher does differently for a game with a runtime game profile (runtime/profiles/<id>; its id is
 * [GameEntry.profileId]). Every such check is here: the rest of the launcher asks these questions and names no game.
 * Before 0.4.14 the ids were repeated in ControlModel, GameGraphics, OverlayModel and MachlatorJni, and checked in place.
 */
object GameProfiles {
    const val CP2077 = "cp2077"
    const val PALWORLD = "palworld"
    const val POE = "pathofexile"

    /** The longest side of a texture, and whether the game's heaps are backed only where used, when memory is saved. */
    private class MemoryProfile(val textureSide: Int, val sparseHeaps: Boolean)

    private val MEMORY_PROFILES = mapOf(
        "com.nacon.robocoproguecity" to MemoryProfile(256, true),       // RoboCop: Rogue City
        "com.ubisoft.assassinscreed.Red" to MemoryProfile(256, true),   // Assassin's Creed Shadows
        // No Man's Sky: 5.3 GiB of textures while a world loads (0.5.14 log), none of them in a heap.
        "uk.co.hellogames.nms" to MemoryProfile(512, false),
    )

    private fun memoryProfile(bundleId: String): MemoryProfile? =
        MEMORY_PROFILES.entries.firstOrNull { bundleId.startsWith(it.key, ignoreCase = true) }?.value

    /** A keyboard-and-mouse template of its own (ControlModel.KBM_CP2077), offered next to the general ones. */
    fun hasOwnKeyboardLayout(id: String?): Boolean = id == CP2077

    /** Groups of engine variables in "Game graphics" (GameGraphics; Cyberpunk 2077's presets, Palworld's view distance). */
    fun hasGraphicsGroups(id: String?): Boolean = id == CP2077 || id == PALWORLD

    /** The note on the game's page that the graphics groups are switched in the game (Cyberpunk 2077's presets). */
    fun hasGraphicsPresetsNote(id: String?): Boolean = id == CP2077

    /** The crowd density setting (GameGraphics.applyPopulation). */
    fun hasPopulation(id: String?): Boolean = id == CP2077

    /** The game's own FSR 3 frame generation menu on its page. */
    fun hasGameFrameGeneration(id: String?): Boolean = id == CP2077

    /** A switch between the game's own gamepad controls and the runtime's pad-as-mouse (Path of Exile). */
    fun hasOwnGamepadSwitch(id: String?): Boolean = id == POE

    /** The in-game "Game graphics" page holds this profile's own settings and is named "Game profile" / "Profile". */
    fun graphicsPageIsProfile(id: String?): Boolean = id == POE

    /** Its "Memory for the game" setting, with its own text; up to 0.4.12 it was the only game with one (a global one). */
    fun hasOwnMemoryText(id: String?): Boolean = id == CP2077

    /** The global "Memory for the game" of 0.4.12 and older was this profile's: carried over into its per-game setting. */
    fun inheritsGlobalMemorySetting(id: String?): Boolean = id == CP2077

    /**
     * Games that run out of memory on phones (by bundle id; owner, 2026-12-19): their page has a panel that saves some,
     * smaller textures and heaps backed only where used (MACHLATOR_TEXTURE_MAX, MACHLATOR_SPARSE_HEAPS).
     */
    fun hasMemoryProfile(bundleId: String): Boolean = memoryProfile(bundleId) != null

    /** Such a game saves memory without being asked: a phone sold with 12 GB or less ([ramMb] 0 = not known). */
    fun savesMemoryByItself(bundleId: String, ramMb: Int): Boolean = hasMemoryProfile(bundleId) && ramMb in 1..12 * 1024

    /** What such a phone starts the game with: the longest side of a texture (0 = as the game made them). */
    fun textureSideByItself(bundleId: String, ramMb: Int): Int =
        if (savesMemoryByItself(bundleId, ramMb)) memoryProfile(bundleId)!!.textureSide else 0

    /** And whether its heaps are backed only where used. */
    fun sparseHeapsByItself(bundleId: String, ramMb: Int): Boolean =
        savesMemoryByItself(bundleId, ramMb) && memoryProfile(bundleId)!!.sparseHeaps

    /**
     * Games whose GPU hangs on Turnip while its LRZ is on (MACHLATOR_TURNIP_NOLRZ, configure_driver in game_runner.cpp):
     * they start without it unless the player unticks the switch. Only games a run without LRZ has helped.
     */
    fun hangsWithLrz(bundleId: String): Boolean = bundleId.startsWith("com.plaion.DeadIsland2", ignoreCase = true)

    /**
     * What a game's Java starts with here (by bundle id; owner, 2026-12-19), before the player's own options, which win.
     * Project Zomboid: its Mac build asks for ZGC, which cannot run here, so its Java falls back to G1 with a heap of 3 GB.
     * The values are the ones the Zomdroid port settled on for Build 42: short collections, unused heap given back soon,
     * equal strings kept once; a phone with 8 GB or less gets 2 GB of heap (the game needs 1.4 to 1.8 GB alive).
     */
    fun javaOptionsByItself(bundleId: String, ramMb: Int): String {
        if (!bundleId.equals("Project Zomboid", ignoreCase = true)) return ""
        val heap = if (ramMb in 1..8 * 1024) "-Xmx2048m " else ""
        return "-Xms512m $heap-XX:MaxGCPauseMillis=120 -XX:+UseStringDeduplication -XX:MinHeapFreeRatio=10 " +
            "-XX:MaxHeapFreeRatio=20 -XX:ParallelGCThreads=6 -XX:ConcGCThreads=2"
    }

    /** Games whose hero walks after the cursor: the pad-as-mouse scheme starts as WALK (by bundle id). */
    fun walksAfterCursor(bundleId: String): Boolean = bundleId.startsWith("com.GGG.PathOfExile", ignoreCase = true)
}
