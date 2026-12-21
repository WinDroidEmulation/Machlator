// PC test of two Android-free pieces of the launcher (0.2.17):
//  - LaunchScript: a bundle's launch shell script read as data (executable, arguments, folder, variables);
//  - StoreInstalls: which store tab shows a game as installed, and the migration of entries from before store ids;
//  - LibraryIds (0.3.59): the library's key of a bundle, where two bundles of one installation have one bundle id.
// Run by tests/test_library/run_launcher_logic_test.py. The script samples are written for this test in the shapes such
// bootstraps take (a .NET / FNA one like ScourgeBringer's, a Unity-style one, a Godot-style one); no game file is used.

import com.K1rAQu.Machlator.AppRelease
import com.K1rAQu.Machlator.GameProfiles
import com.K1rAQu.Machlator.RecordNames
import com.K1rAQu.Machlator.RecordedHudPlace
import com.K1rAQu.Machlator.LaunchScript
import com.K1rAQu.Machlator.LibraryIds
import com.K1rAQu.Machlator.NpuFiles
import com.K1rAQu.Machlator.NpuPacks
import com.K1rAQu.Machlator.StoreInstalls
import com.K1rAQu.Machlator.RunningGameNotice
import com.K1rAQu.Machlator.RuntimeVars

private var failures = 0
private var checks = 0

private fun check(what: String, ok: Boolean, detail: String = "") {
    checks++
    if (ok) println("ok   $what") else { failures++; println("FAIL $what ${if (detail.isNotEmpty()) "-- $detail" else ""}") }
}

private fun <T> eq(what: String, got: T, want: T) = check(what, got == want, "got <$got>, want <$want>")

private val APP = "/storage/emulated/0/Games/Demo/Demo.app"
private val MACOS = "$APP/Contents/MacOS"

private fun parse(text: String, script: String = "$MACOS/Launch.sh") = LaunchScript.parse(text, script)

fun launchOptionsTests() {
    fun args(text: String) = LaunchScript.launchOptions(text).args
    eq("options: none", args("  \n "), emptyList<String>())
    eq("options: words", args("-windowed  -w 1280\n-nosound"), listOf("-windowed", "-w", "1280", "-nosound"))
    eq("options: quotes", args("-name \"My World\" -x='a b' \"\""), listOf("-name", "My World", "-x=a b", ""))
    eq("options: backslashes", args("a\\ b \"c\\\"d\" 'e\\f' \"g\\h\""), listOf("a b", "c\"d", "e\\f", "g\\h"))
    eq("options: an unclosed quote", args("-a \"b c"), listOf("-a", "b c"))
    val steam = LaunchScript.launchOptions("A=1 B=\"x y\" wrapper %command% -novid C=2")
    eq("options: %command% variables", steam.env, listOf("A=1", "B=x y"))
    eq("options: %command% arguments", steam.args, listOf("-novid", "C=2"))
    eq("options: NAME=value alone is an argument", args("C=2"), listOf("C=2"))
}

fun runtimeVarsTests() {
    eq("vars: a line added", RuntimeVars.with("A=1", "B", "2"), "A=1\nB=2")
    eq("vars: a line replaced", RuntimeVars.with("export B = 5\n\nA=1\nBB=3", "B", "2"), "A=1\nBB=3\nB=2")
    eq("vars: a line removed", RuntimeVars.with("A=1\nB=2\n# B=3\nword", "B", null), "A=1\n# B=3\nword")
    eq("switch: off by default, not set / set", listOf(null, "1").map { RuntimeVars.ticked(it, "1", false) }, listOf(false, true))
    eq("switch: on by default, not set / turned off / set to on by hand",
        listOf(null, "0", "1").map { RuntimeVars.ticked(it, "0", true) }, listOf(true, false, true))
    eq("switch: the line of a tick and of no tick, off by default",
        listOf(true, false).map { RuntimeVars.valueFor(it, "1", false) }, listOf("1", null))
    eq("switch: the line of a tick and of no tick, on by default",
        listOf(true, false).map { RuntimeVars.valueFor(it, "0", true) }, listOf(null, "0"))
    eq("switch: an emptied field (no line) is every default",
        listOf("1" to false, "0" to true, "off" to true).map { (v, on) ->
            RuntimeVars.ticked(null, v, on) }, listOf(false, true, true))
    fun moved(text: String, profile: Boolean = false) = RuntimeVars.moveOut(text, profile).let { it.text to it.textureSide }
    eq("vars: the old switches leave the field",
        moved("MACHLATOR_TEXTURE_MAX=256\nMACHLATOR_SPARSE_HEAPS=1\nMACHLATOR_DRIVER_HEAP=1"), "MACHLATOR_SPARSE_HEAPS=1" to 256)
    eq("vars: the last of two lines counts", moved("MACHLATOR_TEXTURE_MAX=256\nexport MACHLATOR_TEXTURE_MAX=\"512\""), "" to 512)
    eq("vars: a size the setting lacks stays", moved("MACHLATOR_TEXTURE_MAX=128"), "MACHLATOR_TEXTURE_MAX=128" to 0)
    eq("vars: the heap turned off stays", moved("MACHLATOR_DRIVER_HEAP=0"), "MACHLATOR_DRIVER_HEAP=0" to 0)
    eq("vars: an empty field", moved(""), "" to 0)
    eq("vars: a memory profile has its own heap switch",
        moved("A=1\nMACHLATOR_SPARSE_HEAPS=1\nMACHLATOR_SPARSE_SYNC=1", true), "A=1\nMACHLATOR_SPARSE_SYNC=1" to 0)
    val robocop = "com.nacon.robocoproguecitysteam"
    eq("memory profile: phones of 8, 12, 16 GB, unknown",
        listOf(7400, 11170, 15100, 0).map { GameProfiles.savesMemoryByItself(robocop, it) }, listOf(true, true, false, false))
    eq("memory profile: Assassin's Creed Shadows", GameProfiles.savesMemoryByItself("com.ubisoft.assassinscreed.Red.mobile", 11170), true)
    val nms = "uk.co.hellogames.nms"
    eq("memory profile: No Man's Sky, textures of 512, heaps as they are",
        GameProfiles.textureSideByItself(nms, 11170) to GameProfiles.sparseHeapsByItself(nms, 11170), 512 to false)
    eq("memory profile: RoboCop, textures of 256, heaps where used",
        GameProfiles.textureSideByItself(robocop, 11170) to GameProfiles.sparseHeapsByItself(robocop, 11170), 256 to true)
    eq("memory profile: nothing by itself with 16 GB",
        GameProfiles.textureSideByItself(nms, 15100) to GameProfiles.sparseHeapsByItself(robocop, 15100), 0 to false)
    eq("memory profile: no texture limit for another game", GameProfiles.textureSideByItself("com.aspyr.civ6.steam", 7400), 0)
    val at = java.time.LocalDateTime.of(2026, 12, 19, 23, 5, 9)
    eq("video name: plain", RecordNames.file("No Man's Sky", at), "No Man's Sky 2026-12-19_23-05-09.mp4")
    eq("video name: signs a file name cannot hold", RecordNames.file("RoboCop: Rogue/City?", at), "RoboCop Rogue City 2026-12-19_23-05-09.mp4")
    eq("video name: no name", RecordNames.file(" ..", at), "Machlator 2026-12-19_23-05-09.mp4")
    eq("video HUD: the picture fills the screen", RecordedHudPlace.of(40f, 20f, 400, 100, 2760, 1260, 1380, 630),
        RecordedHudPlace(20, 10, 200, 50, 0.5f))
    eq("video HUD: the card stands beside a 16:9 picture", RecordedHudPlace.of(-200f, 20f, 400, 100, 1920, 1080, 1280, 720)
        ?.let { it.x to it.y }, 0 to 13)
    eq("video HUD: at the far corner it stays inside", RecordedHudPlace.of(1700f, 1000f, 401, 99, 1920, 1080, 1280, 720)
        ?.let { it.x + it.w to it.y + it.h }, 1280 to 720)
    eq("video HUD: a card wider than the picture is made smaller", RecordedHudPlace.of(0f, 0f, 2000, 100, 1000, 500, 1000, 500)?.w, 1000)
    eq("video HUD: not laid out yet", RecordedHudPlace.of(0f, 0f, 0, 0, 1000, 500, 1000, 500), null)
    eq("Java options: none for another game", GameProfiles.javaOptionsByItself("com.aspyr.civ6.steam", 7400), "")
    eq("Java options: Project Zomboid with 12 GB keeps the game's own heap",
        GameProfiles.javaOptionsByItself("Project Zomboid", 11170).let { it.contains("-Xmx") to it.contains("MaxGCPauseMillis=120") }, false to true)
    eq("Java options: 2 GB of heap with 8 GB", GameProfiles.javaOptionsByItself("Project Zomboid", 7400).contains("-Xmx2048m"), true)
    eq("LRZ on Turnip: off for Dead Island 2 only",
        listOf("com.plaion.DeadIsland2", "jp.co.capcom.VillageUS", "").map { GameProfiles.hangsWithLrz(it) }, listOf(true, false, false))
    eq("memory profile: no other game", GameProfiles.savesMemoryByItself("com.aspyr.civ6.steam", 7400), false)
}

fun launchScriptTests() {
    // 1. The .NET Core bootstrap shape (backquoted dirname, uname test, export into DYLD_LIBRARY_PATH, a test on an
    //    unset variable, chmod, then the binary with $@).
    val dotnet = """
        #!/bin/bash
        # bootstrap for a .NET game
        cd "`dirname "${'$'}0"`"
        OSNAME=`uname`
        if [ "${'$'}OSNAME" == "Darwin" ]; then
        	export DYLD_LIBRARY_PATH=${'$'}DYLD_LIBRARY_PATH:./
        	if [ "${'$'}HOST_INSERT" != "" ] && [ "${'$'}DYLD_INSERT_LIBRARIES" == "" ]; then
        		export DYLD_INSERT_LIBRARIES="${'$'}HOST_INSERT"
        	fi
        else
        	LD_LIBRARY_PATH=./
        	export LD_LIBRARY_PATH
        fi
        chmod +x ./Demo
        ./Demo ${'$'}@
    """.trimIndent()
    val p1 = parse(dotnet)
    eq("dotnet: executable", p1.executable, "$MACOS/Demo")
    eq("dotnet: no arguments", p1.args, emptyList<String>())
    eq("dotnet: working folder", p1.workDir, MACOS)
    eq("dotnet: DYLD_LIBRARY_PATH", p1.env["DYLD_LIBRARY_PATH"], ":./")
    check("dotnet: no DYLD_INSERT_LIBRARIES", !p1.env.containsKey("DYLD_INSERT_LIBRARIES"), p1.env.toString())
    check("dotnet: Linux branch skipped", !p1.env.containsKey("LD_LIBRARY_PATH"), p1.env.toString())

    // 2. $(cd "$(dirname "$0")" && pwd), a variable path, exec, arguments and "$@".
    val exec = """
        #!/bin/sh
        set -e
        HERE="${'$'}(cd "${'$'}(dirname "${'$'}0")" && pwd)"
        export GAME_DATA="${'$'}HERE/../Resources/Data"
        export LANG=${'$'}{LANG:-en_US.UTF-8}
        exec "${'$'}HERE/Game Binary" -screen-fullscreen 1 --data "${'$'}GAME_DATA" "${'$'}@"
    """.trimIndent()
    val p2 = parse(exec)
    eq("exec: executable", p2.executable, "$MACOS/Game Binary")
    eq("exec: arguments", p2.args, listOf("-screen-fullscreen", "1", "--data", "$MACOS/../Resources/Data"))
    eq("exec: LANG default", p2.env["LANG"], "en_US.UTF-8")
    eq("exec: GAME_DATA", p2.env["GAME_DATA"], "$MACOS/../Resources/Data")

    // 3. A launcher.sh at the bundle's root that cd's into Contents/MacOS, an architecture test, and comments after code.
    val root = """
        #!/usr/bin/env bash
        BASE=${'$'}(dirname "${'$'}0")   # the .app
        cd "${'$'}BASE/Contents/MacOS"
        if [[ "${'$'}(uname -m)" == "arm64" ]]; then
          BIN=./game_arm64
        elif [ "${'$'}(uname -m)" = "x86_64" ]; then
          BIN=./game_x86
        else
          BIN=./game_any
        fi
        "${'$'}BIN" --windowed
    """.trimIndent()
    val p3 = parse(root, "$APP/launcher.sh")
    eq("root: executable (arm64 branch)", p3.executable, "$MACOS/game_arm64")
    eq("root: arguments", p3.args, listOf("--windowed"))
    eq("root: working folder", p3.workDir, MACOS)

    // 4. Line continuations, ';'-separated statements and a plain NAME=value prefix on the start line.
    val cont = "#!/bin/sh\ncd \"\$(dirname \"\$0\")\"; export A=1\nMODE=fast ./Runner \\\n  --level 3 \\\n  \"\$*\"\n"
    val p4 = parse(cont)
    eq("cont: executable", p4.executable, "$MACOS/Runner")
    eq("cont: arguments", p4.args, listOf("--level", "3"))
    eq("cont: exported A", p4.env["A"], "1")
    eq("cont: start-line variable", p4.env["MODE"], "fast")

    // 5. A script that starts nothing.
    val none = "#!/bin/sh\necho hello\n"
    check("none: no executable", parse(none).executable == null)

    // 6. A test it cannot decide is false, and noted.
    val unknown = "#!/bin/sh\nif some_command --check; then\n ./A\nelse\n ./B\nfi\n"
    val p6 = parse(unknown)
    eq("unknown condition: else branch", p6.executable, "$MACOS/B")
    check("unknown condition: noted", p6.notes.isNotEmpty())
}

fun storeInstallsTests() {
    val dir = "/storage/emulated/0/Games"
    val recs = listOf(
        // Steam, with its id (0.2.17 on).
        StoreInstalls.Rec("steam", "123", "$dir/Demo", "$dir/Demo/Demo.app"),
        // GOG, before 0.2.17: no id yet.
        StoreInstalls.Rec("gog", "", "$dir/Other Game", "$dir/Other Game/Other.app"),
        // Added by hand into a folder named like a store's game.
        StoreInstalls.Rec("", "", "", "$dir/Hand/Hand.app"),
    )
    check("steam row of its own game", StoreInstalls.isInstalled(recs, "steam", "123", "$dir/Demo"))
    check("gog row of the same title is not installed", !StoreInstalls.isInstalled(recs, "gog", "999", "$dir/Demo"))
    check("epic row of the same title is not installed", !StoreInstalls.isInstalled(recs, "epic", "Demo", "$dir/Demo"))
    check("steam row of another id in the same folder", !StoreInstalls.isInstalled(recs, "steam", "124", "$dir/Demo"))
    check("legacy gog entry matches by folder", StoreInstalls.isInstalled(recs, "gog", "777", "$dir/Other Game/"))
    check("legacy gog entry is not steam's", !StoreInstalls.isInstalled(recs, "steam", "5", "$dir/Other Game"))
    check("hand-added game is no store's", !StoreInstalls.isInstalled(recs, "steam", "1", "$dir/Hand"))

    val m = StoreInstalls.migrate(recs, "gog", listOf("777" to "$dir/Other Game", "778" to "$dir/Third"))
    eq("migration gives the legacy gog entry its id", m, mapOf(1 to "777"))
    val ambiguous = StoreInstalls.migrate(recs, "gog", listOf("777" to "$dir/Other Game", "778" to "$dir/Other Game"))
    eq("two games for one folder: no id", ambiguous, emptyMap<Int, String>())
    eq("migration leaves other stores alone", StoreInstalls.migrate(recs, "steam", listOf("9" to "$dir/Other Game")), emptyMap<Int, String>())
}

/** The list as GameLibrary.add changes it: the entry with the bundle's key goes, the bundle's entry comes. */
private fun added(list: List<LibraryIds.Rec>, bundleId: String, appDir: String, beside: List<String> = emptyList()): List<LibraryIds.Rec> {
    val id = LibraryIds.keyFor(list, bundleId, appDir, beside)
    return list.filter { it.id != id } + LibraryIds.Rec(id, appDir)
}

private fun shown(list: List<LibraryIds.Rec>) = list.map { it.id to it.appDir }

fun libraryIdsTests() {
    // The Long Dark from Steam with WINTERMUTE (issue 13): three bundles in one folder, two with one bundle id.
    val tld = "com.Hinterland.The-Long-Dark"
    val old = "com.Hinterland.TheLongDark"
    val dir = "/storage/emulated/0/Games/The Long Dark"
    val root = "$dir/tld.app"
    val ep5 = "$dir/tld_dlc/episode5/tld.app"
    val wm = "$dir/tld_dlc/wintermute/tld.app"
    val all = listOf(root, ep5, wm)
    var lib = emptyList<LibraryIds.Rec>()
    lib = added(lib, tld, root, all)
    lib = added(lib, tld, ep5, all)
    lib = added(lib, old, wm, all)
    eq("one installation, two bundles of one id: both stay", shown(lib), listOf(tld to root, "$tld~episode5" to ep5, old to wm))
    eq("the bundle id of a tagged key", LibraryIds.bundleIdOf("$tld~episode5"), tld)
    eq("the bundle id of a plain key", LibraryIds.bundleIdOf(tld), tld)
    // The same installation read again (files checked, an add-on added): nothing moves.
    var again = lib
    for ((id, path) in listOf(tld to root, tld to ep5, old to wm)) again = added(again, id, path, all)
    eq("added again: the same keys", shown(again).toSet(), shown(lib).toSet())
    // What 0.3.58 left behind: Episode 5 under the plain key, the survival game not listed. It comes back beside it.
    val broken = listOf(LibraryIds.Rec(tld, ep5), LibraryIds.Rec(old, wm))
    eq("the bundle an earlier version left out: its own key", shown(added(broken, tld, root, all)),
        listOf(tld to ep5, old to wm, "$tld~The_Long_Dark" to root))
    // A game that starts another app of its own with its bundle id keeps its tile.
    eq("the app a game asked for: both stay", shown(added(listOf(LibraryIds.Rec(tld, root)), tld, ep5, listOf(root))),
        listOf(tld to root, "$tld~episode5" to ep5))
    // As before: the same game somewhere else (moved, a second copy) takes the entry's place and its key.
    eq("another place, nothing said to belong together: replaced", shown(added(listOf(LibraryIds.Rec(tld, root)), tld, "/sdcard/x/tld.app")),
        listOf(tld to "/sdcard/x/tld.app"))
    // An installation of two such bundles moved: each new bundle takes the key of the one it was.
    val to = "/storage/ABCD-1234/Games/TLD"
    val moved = listOf("$to/tld.app", "$to/tld_dlc/episode5/tld.app")
    var m = lib
    m = added(m, tld, moved[0], moved)
    m = added(m, tld, moved[1], moved)
    eq("a moved installation keeps its keys", shown(m).toSet(), setOf(old to wm, tld to moved[0], "$tld~episode5" to moved[1]))
    // Two folders of one name: the second key gets a number.
    val three = listOf("/g/G.app", "/g/a/x/G.app", "/g/b/x/G.app")
    var t = emptyList<LibraryIds.Rec>()
    for (p in three) t = added(t, "com.x.g", p, three)
    eq("two holders of one name", t.map { it.id }, listOf("com.x.g", "com.x.g~x", "com.x.g~x-2"))
    eq("a tag keeps to the characters of a key", LibraryIds.tagOf("/s/Игры (new)/A B.app/"), "Игры__new_")
    eq("a bundle at the top of the storage", LibraryIds.tagOf("/tld.app"), "2")
    // Other games are not looked at.
    eq("another bundle id: untouched", shown(added(lib, "com.other.game", "$dir/Other.app", all)).take(3), shown(lib))

    // Tiles: the bundles under the one bundle at the top of an installation are that game's further programs.
    fun tiles(vararg e: Triple<String, String, String>) = e.map { LibraryIds.Tile(it.first, it.second, it.third) }
    eq("three bundles of one installation: the two under the top one are its parts",
        LibraryIds.partsOf(tiles(Triple(tld, root, dir), Triple("$tld~episode5", ep5, dir), Triple(old, wm, "$dir/"))),
        mapOf("$tld~episode5" to tld, old to tld))
    eq("only the add-on was downloaded (nothing at the top): every tile stays",
        LibraryIds.partsOf(tiles(Triple(tld, ep5, dir), Triple(old, wm, dir))), emptyMap<String, String>())
    eq("two bundles at the top: every tile stays",
        LibraryIds.partsOf(tiles(Triple("a", "$dir/A.app", dir), Triple("b", "$dir/B.app", dir), Triple("c", "$dir/x/C.app", dir))),
        emptyMap<String, String>())
    eq("games the player added (no installation folder) are never parts",
        LibraryIds.partsOf(tiles(Triple(tld, root, ""), Triple("$tld~episode5", ep5, ""))), emptyMap<String, String>())
    eq("one bundle in an installation: no parts", LibraryIds.partsOf(tiles(Triple(tld, root, dir))), emptyMap<String, String>())
    eq("two installations are judged apart",
        LibraryIds.partsOf(tiles(Triple(tld, root, dir), Triple(old, wm, dir), Triple("g", "/g/G.app", "/g"), Triple("h", "/g/sub/H.app", "/g"),
            Triple("solo", "/s/S.app", "/s"))),
        mapOf(old to tld, "h" to "g"))
}

fun runningGameNoticeTests() {
    // 0.2.26: the ongoing notification named Cyberpunk 2077 for every game (Frostpunk 2 was the report).
    val en = { e: String, _: String, _: String -> e }
    val ru = { _: String, r: String, _: String -> r }
    val uk = { _: String, _: String, u: String -> u }
    eq("notice: title is the running game", RunningGameNotice.title("Frostpunk 2"), "Frostpunk 2")
    eq("notice: another game, its own title", RunningGameNotice.title("Lies of P"), "Lies of P")
    eq("notice: text names the app, not a game", RunningGameNotice.text("Frostpunk 2", en), "Running in Machlator")
    eq("notice: Russian text", RunningGameNotice.text("Frostpunk 2", ru), "Запущена в Machlator")
    eq("notice: Ukrainian text", RunningGameNotice.text("Frostpunk 2", uk), "Запущено в Machlator")
    eq("notice: unknown name, generic Ukrainian text", RunningGameNotice.text(null, uk), "Гру запущено")
    for (g in listOf("Frostpunk 2", "Stray", "Saleblazers", "", null)) {
        val all = RunningGameNotice.title(g) + " " + RunningGameNotice.text(g, en) + " " + RunningGameNotice.text(g, ru)
        check("notice: no other game named for <$g>", !all.contains("Cyberpunk"), all)
    }
    eq("notice: unknown name, app title", RunningGameNotice.title(""), "Machlator")
    eq("notice: null name, app title", RunningGameNotice.title(null), "Machlator")
    eq("notice: blank name, app title", RunningGameNotice.title("  \t\n "), "Machlator")
    eq("notice: unknown name, generic text", RunningGameNotice.text(" ", en), "A game is running")
    eq("notice: unknown name, generic Russian text", RunningGameNotice.text(null, ru), "Игра запущена")
    eq("notice: control characters and runs of spaces", RunningGameNotice.title(" Game\u0000\n  Name\t2 "), "Game Name 2")
    val long = "N".repeat(200)
    val cut = RunningGameNotice.title(long)
    eq("notice: long name capped", cut.length, RunningGameNotice.MAX_TITLE)
    check("notice: long name ends with an ellipsis", cut.endsWith("…"), cut)
    eq("notice: unicode name kept", RunningGameNotice.title("Киберпанк — «Ultimate» ✓"), "Киберпанк — «Ultimate» ✓")
}

fun appReleaseTests() {
    check("update: 0.3.10 after 0.3.9", AppRelease.newer("0.3.10", "0.3.9"))
    check("update: 0.4.0 after 0.3.99", AppRelease.newer("0.4.0", "0.3.99"))
    check("update: the same version is not newer", !AppRelease.newer("v0.3.10", "0.3.10"))
    check("update: an older release is not newer", !AppRelease.newer("0.3.10", "0.3.12"))
    check("update: not a version", !AppRelease.newer("nightly", "0.3.10") && !AppRelease.newer("0.3.11", "?"))
    val sha = "f4465e850ff64c273d4e1ba5ea6b8b1a996e1dbb5b543da7da602b9fa01eb892"
    val base = "https://github.com/K1rAQu/Machlator/releases/download/v0.3.10/"
    fun asset(name: String = "Machlator-0.3.10.apk", url: String = base + name, size: Long = 17471025, digest: String = "sha256:$sha") =
        AppRelease.Asset(name, url, size, digest)
    val r = AppRelease.of("v0.3.10", listOf(asset(name = "notes.txt"), asset()))
    eq("update: version", r?.version, "0.3.10")
    eq("update: checksum", r?.sha256, sha)
    eq("update: address", r?.url, base + "Machlator-0.3.10.apk")
    eq("update: page", r?.page, "https://github.com/K1rAQu/Machlator/releases/tag/v0.3.10")
    check("update: no APK", AppRelease.of("v0.3.10", emptyList()) == null)
    check("update: the APK of another version", AppRelease.of("v0.3.11", listOf(asset())) == null)
    check("update: no checksum", AppRelease.of("v0.3.10", listOf(asset(digest = ""))) == null)
    check("update: another site", AppRelease.of("v0.3.10", listOf(asset(url = "https://example.com/Machlator-0.3.10.apk"))) == null)
    check("update: plain http", AppRelease.of("v0.3.10", listOf(asset(url = "http://github.com/K1rAQu/Machlator/releases/download/v0.3.10/Machlator-0.3.10.apk"))) == null)
    check("update: absurd size", AppRelease.of("v0.3.10", listOf(asset(size = 1L shl 40))) == null)
    check("update: tag without a version", AppRelease.of("latest", listOf(asset())) == null)

    // A release with the APKs of the renamed builds: each copy takes its own, the app itself never one of theirs.
    val three = listOf(asset(name = "Machlator-0.3.10-ludashi.apk"), asset(name = "Machlator-0.3.10-pubg.apk"), asset())
    for ((pkg, variant) in AppRelease.VARIANTS)
        eq("variant: the APK of $pkg", AppRelease.of("v0.3.10", three, variant = variant)?.url, base + "Machlator-0.3.10$variant.apk")
    eq("variant: the app itself", AppRelease.of("v0.3.10", three)?.url, base + "Machlator-0.3.10.apk")
    check("variant: a release without its APK", AppRelease.of("v0.3.10", listOf(asset()), variant = "-pubg") == null)
    check("variant: a release with the renamed ones only", AppRelease.of("v0.3.10", three.take(2)) == null)

    // Channels: releases only, or test builds (pre-releases) too.
    fun listed(v: String, pre: Boolean = false, draft: Boolean = false, apk: Boolean = true) = AppRelease.Listed("v$v",
        if (apk) listOf(asset(name = "Machlator-$v.apk", url = "https://github.com/K1rAQu/Machlator/releases/download/v$v/Machlator-$v.apk")) else emptyList(),
        pre, draft, "2026-12-11T20:04:01Z", "**Fixes.** More.")
    // GitHub's order: newest made first, a pre-release above the release.
    val list = listOf(listed("0.3.25", pre = true), listed("0.3.23", pre = true), listed("0.3.21"), listed("0.3.20"))
    eq("channel: releases skip test builds", AppRelease.pick(list, false)?.version, "0.3.21")
    eq("channel: test builds take the newest", AppRelease.pick(list, true)?.version, "0.3.25")
    check("channel: the pick says it is a test build", AppRelease.pick(list, true)?.prerelease == true)
    eq("channel: a release newer than every test build wins",
        AppRelease.pick(listOf(listed("0.3.25", pre = true), listed("0.3.30")), true)?.version, "0.3.30")
    eq("channel: by version, not by list order", AppRelease.pick(listOf(listed("0.3.9"), listed("0.3.10")), false)?.version, "0.3.10")
    eq("channel: never a draft", AppRelease.pick(listOf(listed("0.3.26", draft = true), listed("0.3.25", pre = true)), true)?.version, "0.3.25")
    eq("channel: a test build without an APK is passed over",
        AppRelease.pick(listOf(listed("0.3.26", pre = true, apk = false), listed("0.3.25", pre = true)), true)?.version, "0.3.25")
    check("channel: nothing installable", AppRelease.pick(listOf(listed("0.3.25", pre = true)), false) == null)
    eq("channel: date kept", AppRelease.pick(list, true)?.published, "2026-12-11T20:04:01Z")

    // Notes: the first paragraph as plain text.
    eq("notes: first paragraph, no emphasis", AppRelease.summary("**A test build** for `Cyberpunk`.\nSecond line.\n\n## Fixes\n- one"),
        "A test build for Cyberpunk. Second line.")
    eq("notes: heading skipped, link text kept", AppRelease.summary("# Machlator 0.3.25\r\n\r\nSee [issue 6](https://github.com/x/y/issues/6) now."),
        "See issue 6 now.")
    eq("notes: empty", AppRelease.summary(""), "")
    val long = AppRelease.summary("word ".repeat(200))
    check("notes: cut at a word with an ellipsis", long.length <= 281 && long.endsWith("…") && !long.contains("wor…"))
}

// --- the files for the NPU ---------------------------------------------------------------------------------------------

/** An archive with the parts' names at the parts' places; the contents are not Qualcomm's, so the check must refuse them. */
private fun npuFilesTests() {
    eq("npu: the owner's kind of phone", NpuFiles.archOf("SM8735"), "73")
    eq("npu: 8 Gen 2, 8 Elite, 8 Elite Gen 5", listOf("SM8550", "SM8750-AC", "SM8850").map { NpuFiles.archOf(it) }, listOf("73", "79", "81"))
    eq("npu: no other chip", listOf("", "MT6991", "SM8475", "SM7675", "s5e9945").map { NpuFiles.archOf(it) }, listOf(null, null, null, null, null))
    for (arch in listOf("73", "75", "79", "81")) {
        val p = NpuFiles.parts(arch)
        eq("npu v$arch: seven files", p.size, 7)
        val sorted = p.sortedBy { it.offset }
        check("npu v$arch: no two overlap in the archive", sorted.zipWithNext().all { (a, b) -> a.offset + 30 + a.entry.length + a.packed <= b.offset })
        check("npu v$arch: the skel goes to adsp, the libraries to lib", p.all { it.target.startsWith("adsp/") == it.name.endsWith("Skel.so") && (it.name.endsWith(".so") || '/' !in it.target) })
    }
    val root = java.io.File(System.getProperty("java.io.tmpdir"), "mlr_npu_${System.nanoTime()}")
    val dir = java.io.File(root, "qnn")
    dir.mkdirs()
    java.io.File(dir, "old").writeText("kept")
    fun answer(name: String, body: ByteArray): java.io.InputStream {
        val packed = java.io.ByteArrayOutputStream()
        java.util.zip.DeflaterOutputStream(packed, java.util.zip.Deflater(9, true)).use { it.write(body) }
        val head = ByteArray(30)
        head[0] = 'P'.code.toByte(); head[1] = 'K'.code.toByte(); head[2] = 3; head[3] = 4; head[8] = 8
        head[26] = name.length.toByte(); head[28] = 5
        // Followed by the next entry, as in the archive: the reader must stop at the end of its own.
        return (head + name.toByteArray() + ByteArray(5) + packed.toByteArray() + ByteArray(300) { 7 }).inputStream()
    }
    fun attempt(source: NpuFiles.Source, cancelled: () -> Boolean = { false }) =
        runCatching { NpuFiles.install(dir, "75", source, cancelled) {} }.exceptionOrNull()?.message ?: "done"
    val first = NpuFiles.parts("75")[0]
    eq("npu: wrong contents are refused", attempt({ _, _ -> answer(first.entry, ByteArray(5000)) }), "${first.name}: damaged on the way")
    eq("npu: another file in its place", attempt({ _, _ -> answer("x", ByteArray(5000)) }), "${first.name}: not where it was")
    eq("npu: something that is no archive", attempt({ _, _ -> ByteArray(9000).inputStream() }), "${first.name}: not where it was")
    eq("npu: the connection ends early", attempt({ _, _ -> ByteArray(9).inputStream() }), "the answer ends too early")
    eq("npu: cancelled", attempt({ _, _ -> answer(first.entry, ByteArray(5000)) }, { true }), "cancelled")
    check("npu: after a failure the old folder is as it was", java.io.File(dir, "old").readText() == "kept" && root.list()!!.toList() == listOf("qnn"))
    check("npu: and does not count as installed", !NpuFiles.installed(dir, "75") && !NpuFiles.installed(dir, null))
    root.deleteRecursively()
}

/** An ELF header of [machine] and [text] after it: what a library of a set looks like to NpuPacks. */
private fun elf(machine: Int, text: String): ByteArray {
    val h = ByteArray(64)
    h[0] = 0x7F; h[1] = 'E'.code.toByte(); h[2] = 'L'.code.toByte(); h[3] = 'F'.code.toByte()
    h[18] = machine.toByte()
    return h + text.toByteArray()
}

private fun tarOf(files: Map<String, ByteArray>, longNames: Boolean = false): ByteArray {
    val out = java.io.ByteArrayOutputStream()
    fun entry(name: String, type: Char, body: ByteArray) {
        val h = ByteArray(512)
        name.toByteArray().take(100).toByteArray().copyInto(h, 0)
        "%011o".format(body.size).toByteArray().copyInto(h, 124)
        h[156] = type.code.toByte()
        "ustar".toByteArray().copyInto(h, 257)
        for (i in 148..155) h[i] = 32
        "%06o".format(h.sumOf { it.toInt() and 0xFF }).toByteArray().copyInto(h, 148)
        h[154] = 0
        out.write(h); out.write(body); out.write(ByteArray((512 - body.size % 512) % 512))
    }
    entry("pack/", '5', ByteArray(0))
    for ((name, body) in files) {
        if (longNames) entry("././@LongLink", 'L', (name + "\u0000").toByteArray())
        entry(if (longNames) "cut" else name, '0', body)
    }
    out.write(ByteArray(1024))
    return out.toByteArray()
}

private fun zipOf(files: Map<String, ByteArray>): ByteArray {
    val out = java.io.ByteArrayOutputStream()
    java.util.zip.ZipOutputStream(out).use { z ->
        for ((name, body) in files) { z.putNextEntry(java.util.zip.ZipEntry(name)); z.write(body); z.closeEntry() }
    }
    return out.toByteArray()
}

private fun npuPacksTests() {
    val files = java.io.File(System.getProperty("java.io.tmpdir"), "mlr_packs_${System.nanoTime()}").apply { mkdirs() }
    val arm = 183
    val dsp = 164
    fun set(vararg archs: String) = linkedMapOf(
        "lib/libQnnHtp.so" to elf(arm, "htp"), "lib/libQnnHtpPrepare.so" to elf(arm, "prepare"),
        "lib/libQnnSystem.so" to elf(arm, "system v2.48.40.260702112233_1 2.48.40")).apply {
        for (a in archs) {
            put("lib/libQnnHtpV${a}Stub.so", elf(arm, "stub $a"))
            put("adsp/libQnnHtpV${a}Skel.so", elf(dsp, "skel $a"))
        }
    }
    fun install(name: String, data: ByteArray, chip: String? = "73", cancelled: Boolean = false) =
        NpuPacks.install(files, name, data.inputStream(), data.size.toLong(), chip, { cancelled }) {}
    fun refusal(data: ByteArray, cancelled: Boolean = false) =
        (runCatching { install("x.tar", data, cancelled = cancelled) }.exceptionOrNull() as? NpuPacks.Refused)?.let { (it.why.name + " " + it.what).trim() } ?: "installed"
    fun zstd(d: ByteArray) = com.github.luben.zstd.Zstd.compress(d)
    fun gz(d: ByteArray) = java.io.ByteArrayOutputStream().also { o -> java.util.zip.GZIPOutputStream(o).use { it.write(d) } }.toByteArray()
    fun xz(d: ByteArray) = java.io.ByteArrayOutputStream().also { o -> org.tukaani.xz.XZOutputStream(o, org.tukaani.xz.LZMA2Options(1)).use { it.write(d) } }.toByteArray()
    fun sum(b: ByteArray) = java.security.MessageDigest.getInstance("SHA-256").digest(b).joinToString("") { "%02x".format(it) }

    check("packs: none at first", NpuPacks.list(files).isEmpty() && NpuPacks.active(files, "73") == null)
    val p = install("neuralscale-npu-v73.tzst", zstd(tarOf(set("73") + mapOf("LICENSES/LICENSE.pdf" to ByteArray(9), "other.bin" to ByteArray(700)))))
    eq("packs: its name", p.title, "QNN 2.48.40.260702 · Hexagon V73")
    eq("packs: the files are where the engine looks", p.dir.walkTopDown().filter { it.isFile }.map { it.relativeTo(p.dir).path.replace('\\', '/') }.toSet(),
        set("73").keys + setOf("LICENSES/LICENSE.pdf", "pack.txt"))
    check("packs: and whole", java.io.File(p.dir, "lib/libQnnHtp.so").readBytes().contentEquals(set("73").getValue("lib/libQnnHtp.so")))
    eq("packs: used without a choice on its chip", NpuPacks.active(files, "73")?.id, p.id)
    check("packs: not on another", NpuPacks.active(files, "79") == null && NpuPacks.active(files, null) == null)

    val both = set("79", "81") + mapOf("adsp/libQnnHtpV81.so" to elf(dsp, "more"), "adsp/libqnnhtpv81.cat" to ByteArray(5))
    eq("packs: of several, the chip's", install("two.tar.gz", gz(tarOf(both)), "79").let { q -> q.arch to java.io.File(q.dir, "adsp").list()!!.toList() }, "79" to listOf("libQnnHtpV79Skel.so"))
    eq("packs: else the newest, with all its files", install("two.tar.xz", xz(tarOf(both))).let { q -> q.arch to java.io.File(q.dir, "adsp").list()!!.toSet() },
        "81" to setOf("libQnnHtpV81Skel.so", "libQnnHtpV81.so", "libqnnhtpv81.cat"))
    eq("packs: three now", NpuPacks.list(files).size, 3)
    NpuPacks.choose(files, "file-2.48.40.260702-v81")
    eq("packs: the player's choice", NpuPacks.active(files, "73")?.arch, "81")
    check("packs: deleted", NpuPacks.delete(files, "file-2.48.40.260702-v81"))
    eq("packs: then the chip's again", NpuPacks.active(files, "73")?.arch, "73")
    eq("packs: the same one again takes its place", install("again.tar", tarOf(set("73"), longNames = true)).id to NpuPacks.list(files).size, p.id to 2)

    val sdk = LinkedHashMap<String, ByteArray>()
    for ((n, b) in set("73")) if (n.startsWith("lib/")) {
        sdk["sdk/lib/x86_64-linux-clang/" + n.substring(4)] = elf(62, "pc")
        sdk["sdk/lib/aarch64-oe-linux-gcc11.2/" + n.substring(4)] = elf(arm, "linux")
        sdk["sdk/lib/aarch64-android/" + n.substring(4)] = b
    } else sdk["sdk/lib/hexagon-v73/unsigned/" + n.substring(5)] = b
    check("packs: from a whole SDK, Android's", install("sdk.zip", zipOf(sdk)).let { String(java.io.File(it.dir, "lib/libQnnHtp.so").readBytes()).endsWith("htp") })
    val old = set("75").mapValues { (n, b) -> if (n.endsWith("System.so")) elf(arm, "no version") else b }
    eq("packs: the version from the file's name", install("qnn-runtime-2.31.0.aar", zipOf(old.mapKeys { "jni/arm64-v8a/" + it.key.substringAfter('/') })).title, "QNN 2.31.0 · Hexagon V75")

    val before = NpuPacks.list(files).map { it.id }
    eq("packs: no skel", refusal(tarOf(set("73") - "adsp/libQnnHtpV73Skel.so")), "MISSING libQnnHtpV73Skel.so")
    eq("packs: no compiler", refusal(tarOf(set("73") - "lib/libQnnHtpPrepare.so")), "MISSING libQnnHtpPrepare.so")
    eq("packs: a PC's library", refusal(tarOf(set("73") + mapOf("lib/libQnnHtp.so" to elf(62, "pc")))), "WRONG_FILE libQnnHtp.so")
    eq("packs: not an archive", refusal(ByteArray(5000) { 65 }), "NOT_ARCHIVE")
    eq("packs: an empty file", refusal(ByteArray(0)), "NOT_ARCHIVE")
    eq("packs: cut short", refusal(tarOf(set("73")).copyOf(2000)), "DAMAGED")
    for ((how, pack) in listOf("zstd" to ::zstd, "gz" to ::gz, "xz" to ::xz))
        eq("packs: cut short inside $how", refusal(pack(tarOf(set("73"))).let { it.copyOf(it.size / 2) }), "DAMAGED")
    eq("packs: cancelled", refusal(tarOf(set("73")), cancelled = true), "CANCELLED")
    val list = set("73").entries.joinToString(",", "{\"files\":{", "}}") { "\"${it.key}\":\"${sum(it.value)}\"" }
    eq("packs: the manifest's sums are right", refusal(tarOf(set("73") + mapOf("manifest.json" to list.toByteArray()))), "installed")
    eq("packs: and one is not", refusal(tarOf(set("73") + mapOf("manifest.json" to list.replace(sum(set("73").getValue("adsp/libQnnHtpV73Skel.so")), "0".repeat(64)).toByteArray()))), "DAMAGED libQnnHtpV73Skel.so")
    eq("packs: a path that leads out writes nothing there", install("out.tar", tarOf(set("73").mapKeys { "../../../" + it.key })).id, p.id)
    eq("packs: what was refused changed nothing", NpuPacks.list(files).map { it.id } to files.list()!!.toList(), before to listOf("npu"))
    java.io.File(p.dir, "lib/libQnnSystem.so").apply { setWritable(true); appendText("x") }
    check("packs: one with a changed file is not offered", NpuPacks.list(files).none { it.id == p.id })
    java.io.File(files, "qnn").mkdirs()
    java.io.File(files, "qnn/version").writeText("2.48.0 v73")
    NpuPacks.list(files)
    check("packs: what is left of the old folder goes", !java.io.File(files, "qnn").exists())
    files.deleteRecursively()
}

fun main() {
    npuFilesTests()
    npuPacksTests()
    launchOptionsTests()
    runtimeVarsTests()
    launchScriptTests()
    storeInstallsTests()
    libraryIdsTests()
    runningGameNoticeTests()
    appReleaseTests()
    println("\n$checks checks, $failures failed")
    if (failures != 0) kotlin.system.exitProcess(1)
}
