package com.ni7o.id5100

import android.graphics.Color
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.SystemBarStyle
import androidx.activity.enableEdgeToEdge
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.Surface
import androidx.compose.ui.Modifier
import com.ni7o.id5100.ui.Id5100NavHost
import com.ni7o.id5100.ui.theme.Id5100Theme
import dagger.hilt.android.AndroidEntryPoint

@AndroidEntryPoint
class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val bars = SystemBarStyle.dark(Color.TRANSPARENT) // the app is dark whatever the phone's theme
        enableEdgeToEdge(bars, bars)
        setContent {
            Id5100Theme {
                Surface(modifier = Modifier.fillMaxSize()) { Id5100NavHost() }
            }
        }
    }
}
