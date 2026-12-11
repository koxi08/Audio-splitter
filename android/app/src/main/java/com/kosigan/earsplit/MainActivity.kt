package com.kosigan.earsplit

import android.Manifest
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.collectAsStateWithLifecycle

private val LeftBlue = Color(0xFF2584F7)
private val RightOrange = Color(0xFFFF8C1E)

class MainActivity : ComponentActivity() {
    private val askNotif = registerForActivityResult(ActivityResultContracts.RequestPermission()) {
        EarService.start(this)
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        EarEngine.init(this)
        if (Build.VERSION.SDK_INT >= 33) askNotif.launch(Manifest.permission.POST_NOTIFICATIONS)
        else EarService.start(this)
        setContent {
            MaterialTheme(colorScheme = if (androidx.compose.foundation.isSystemInDarkTheme()) darkColorScheme(primary = LeftBlue) else lightColorScheme(primary = LeftBlue)) {
                EarSplitScreen()
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun EarSplitScreen() {
    val ctx = LocalContext.current
    val rows by EarEngine.rows.collectAsStateWithLifecycle()
    val running by EarEngine.running.collectAsStateWithLifecycle()

    Scaffold(
        topBar = { TopAppBar(title = { Text("EarSplit", fontWeight = FontWeight.Bold) }) },
        bottomBar = {
            Surface(tonalElevation = 3.dp) {
                Row(
                    Modifier.fillMaxWidth().navigationBarsPadding().padding(16.dp, 12.dp),
                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                ) {
                    OutlinedButton(onClick = { EarEngine.swapAll() }, modifier = Modifier.weight(1f)) {
                        Text("⇄  Swap left / right")
                    }
                }
            }
        }
    ) { pad ->
        LazyColumn(
            Modifier.fillMaxSize().padding(pad),
            contentPadding = PaddingValues(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            item {
                Card {
                    Row(Modifier.fillMaxWidth().padding(16.dp), verticalAlignment = Alignment.CenterVertically) {
                        Column(Modifier.weight(1f)) {
                            Text(if (running) "EarSplit is on" else "EarSplit is off", fontWeight = FontWeight.SemiBold)
                            Text(
                                if (running) "Keeps working in the background" else "Turn on to apply your ear settings",
                                style = MaterialTheme.typography.bodySmall
                            )
                        }
                        Switch(checked = running, onCheckedChange = {
                            if (it) EarService.start(ctx) else EarService.stop(ctx)
                        })
                    }
                }
            }
            item {
                Text(
                    "Start music in an app (Spotify, YouTube Music, your music player…). It appears here — then pick which ear it plays in. " +
                        "If an app doesn't show up, pause and play again after turning EarSplit on.",
                    style = MaterialTheme.typography.bodyMedium
                )
            }
            if (rows.isEmpty()) {
                item {
                    Text(
                        "No apps yet. Turn EarSplit on, then play a song.",
                        style = MaterialTheme.typography.bodyMedium,
                        color = MaterialTheme.colorScheme.outline,
                        modifier = Modifier.padding(vertical = 24.dp)
                    )
                }
            }
            items(rows, key = { it.pkg }) { row -> AppCard(row) }
            item {
                Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceVariant)) {
                    Text(
                        "Tip: most games don't share their sound with other apps, so they won't appear here and stay in both ears. " +
                            "Put your music in one ear — the game is then easy to hear on the other side.",
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.padding(16.dp)
                    )
                }
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun AppCard(row: AppRow) {
    ElevatedCard {
        Column(Modifier.fillMaxWidth().padding(16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                val (dot, txt) = when (row.status) {
                    AppStatus.CONNECTED -> Color(0xFF2EB86B) to "Connected"
                    AppStatus.BLOCKED -> Color(0xFFE5484D) to "Can't control this app"
                    AppStatus.WAITING -> Color.Gray to "Not playing"
                }
                Column(Modifier.weight(1f)) {
                    Text(row.label, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Box(Modifier.size(8.dp).padding(0.dp)) {
                            Surface(shape = CircleShape, color = dot, modifier = Modifier.fillMaxSize()) {}
                        }
                        Spacer(Modifier.width(6.dp))
                        Text(txt, style = MaterialTheme.typography.bodySmall)
                    }
                }
                if (row.ear != Ear.BOTH && row.status == AppStatus.WAITING) {
                    TextButton(onClick = { EarEngine.forget(row.pkg) }) { Text("Forget") }
                }
            }
            Spacer(Modifier.height(12.dp))
            val options = listOf(Ear.LEFT to "◀ Left", Ear.BOTH to "Both", Ear.RIGHT to "Right ▶")
            SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
                options.forEachIndexed { i, (ear, label) ->
                    val activeColor = when (ear) { Ear.LEFT -> LeftBlue; Ear.RIGHT -> RightOrange; Ear.BOTH -> MaterialTheme.colorScheme.secondaryContainer }
                    SegmentedButton(
                        selected = row.ear == ear,
                        onClick = { EarEngine.setEar(row.pkg, ear) },
                        shape = SegmentedButtonDefaults.itemShape(i, options.size),
                        colors = SegmentedButtonDefaults.colors(
                            activeContainerColor = activeColor,
                            activeContentColor = if (ear == Ear.BOTH) MaterialTheme.colorScheme.onSecondaryContainer else Color.White
                        ),
                        icon = {}
                    ) { Text(label) }
                }
            }
        }
    }
}
