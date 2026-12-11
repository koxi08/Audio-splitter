package com.kosigan.earsplit

import android.content.Context
import android.content.SharedPreferences
import android.content.pm.PackageManager
import android.media.audiofx.DynamicsProcessing
import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

enum class Ear { LEFT, BOTH, RIGHT }

enum class AppStatus { CONNECTED, BLOCKED, WAITING }

data class AppRow(val pkg: String, val label: String, val ear: Ear, val status: AppStatus)

/**
 * Keeps track of the audio sessions other apps have shared with us
 * (ACTION_OPEN_AUDIO_EFFECT_CONTROL_SESSION) and silences the left or right
 * channel of each one with a DynamicsProcessing effect.
 */
object EarEngine {
    private const val TAG = "EarSplit"
    private const val MUTE_DB = -96f

    private class Session(val pkg: String, var effect: DynamicsProcessing? = null, var failed: Boolean = false)

    private lateinit var app: Context
    private lateinit var prefs: SharedPreferences
    private val sessions = mutableMapOf<Int, Session>()
    private val labels = mutableMapOf<String, String>()

    private val _rows = MutableStateFlow<List<AppRow>>(emptyList())
    val rows: StateFlow<List<AppRow>> = _rows

    val running = MutableStateFlow(false)

    @Synchronized
    fun init(ctx: Context) {
        if (::app.isInitialized) return
        app = ctx.applicationContext
        prefs = app.getSharedPreferences("ears", Context.MODE_PRIVATE)
        publish()
    }

    fun earFor(pkg: String): Ear =
        runCatching { Ear.valueOf(prefs.getString(pkg, Ear.BOTH.name)!!) }.getOrDefault(Ear.BOTH)

    @Synchronized
    fun setEar(pkg: String, ear: Ear) {
        if (ear == Ear.BOTH) prefs.edit().remove(pkg).apply()
        else prefs.edit().putString(pkg, ear.name).apply()
        sessions.filterValues { it.pkg == pkg }.keys.forEach { apply(it) }
        publish()
    }

    @Synchronized
    fun swapAll() {
        val e = prefs.edit()
        prefs.all.forEach { (pkg, v) ->
            when (v) {
                Ear.LEFT.name -> e.putString(pkg, Ear.RIGHT.name)
                Ear.RIGHT.name -> e.putString(pkg, Ear.LEFT.name)
            }
        }
        e.apply()
        sessions.keys.toList().forEach { apply(it) }
        publish()
    }

    @Synchronized
    fun forget(pkg: String) {
        setEar(pkg, Ear.BOTH)
    }

    @Synchronized
    fun onSessionOpened(sessionId: Int, pkg: String) {
        val existing = sessions[sessionId]
        if (existing != null && existing.pkg == pkg) { apply(sessionId); publish(); return }
        existing?.effect?.release()
        sessions[sessionId] = Session(pkg)
        apply(sessionId)
        publish()
    }

    @Synchronized
    fun onSessionClosed(sessionId: Int) {
        sessions.remove(sessionId)?.effect?.release()
        publish()
    }

    @Synchronized
    fun releaseAll() {
        sessions.values.forEach { it.effect?.release() }
        sessions.clear()
        publish()
    }

    private fun apply(sessionId: Int) {
        val s = sessions[sessionId] ?: return
        val ear = earFor(s.pkg)
        if (ear == Ear.BOTH) {
            s.effect?.release(); s.effect = null; s.failed = false
            return
        }
        try {
            val fx = s.effect ?: createEffect(sessionId).also { s.effect = it }
            fx.setInputGainbyChannel(0, if (ear == Ear.LEFT) 0f else MUTE_DB)
            fx.setInputGainbyChannel(1, if (ear == Ear.RIGHT) 0f else MUTE_DB)
            fx.enabled = true
            s.failed = !fx.hasControl()
        } catch (t: Throwable) {
            Log.w(TAG, "Could not control session $sessionId of ${s.pkg}", t)
            s.effect?.release(); s.effect = null; s.failed = true
        }
    }

    private fun createEffect(sessionId: Int): DynamicsProcessing {
        val cfg = DynamicsProcessing.Config.Builder(
            DynamicsProcessing.VARIANT_FAVOR_FREQUENCY_RESOLUTION,
            2,            // stereo: channel 0 = left, 1 = right
            false, 0,     // pre-EQ
            false, 0,     // multiband compressor
            false, 0,     // post-EQ
            false         // limiter
        ).build()
        // High priority so we keep control even if an equalizer app attaches too.
        return DynamicsProcessing(Int.MAX_VALUE, sessionId, cfg)
    }

    private fun labelFor(pkg: String): String = labels.getOrPut(pkg) {
        try {
            val pm = app.packageManager
            pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString()
        } catch (e: PackageManager.NameNotFoundException) { pkg }
    }

    private fun publish() {
        if (!::app.isInitialized) return
        val pkgs = (sessions.values.map { it.pkg } + prefs.all.keys).toSet()
        _rows.value = pkgs.map { pkg ->
            val mine = sessions.values.filter { it.pkg == pkg }
            val status = when {
                mine.isEmpty() -> AppStatus.WAITING
                mine.any { it.failed } -> AppStatus.BLOCKED
                else -> AppStatus.CONNECTED
            }
            AppRow(pkg, labelFor(pkg), earFor(pkg), status)
        }.sortedWith(compareBy({ it.status == AppStatus.WAITING }, { it.label.lowercase() }))
    }
}
