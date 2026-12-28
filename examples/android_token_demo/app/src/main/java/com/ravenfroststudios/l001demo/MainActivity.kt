// L001 - Created by RavenFrostStudios.
package com.ravenfroststudios.l001demo

import android.app.Activity
import android.graphics.Color
import android.graphics.Typeface
import android.os.Bundle
import android.text.InputFilter
import android.view.View
import android.view.inputmethod.InputMethodManager
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.io.IOException
import java.util.concurrent.Executors

class MainActivity : Activity() {
    private val worker = Executors.newSingleThreadExecutor()
    private lateinit var prompt: EditText
    private lateinit var predict: Button
    private lateinit var result: TextView

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val background = Color.rgb(245, 248, 246)
        val ink = Color.rgb(23, 49, 41)
        window.statusBarColor = background
        window.navigationBarColor = background
        window.decorView.systemUiVisibility =
            View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR or View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR
        val margin = (24 * resources.displayMetrics.density).toInt()
        val column = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(margin, margin, margin, margin)
            setBackgroundColor(background)
        }
        fun addText(text: String, size: Float) = TextView(this).apply {
            this.text = text
            textSize = size
            setTextColor(ink)
            setPadding(0, margin / 2, 0, margin / 2)
            column.addView(this)
        }
        addText(getString(R.string.app_name), 32f).setTypeface(null, Typeface.BOLD)
        addText("Predict one token offline from a prompt of up to six words.", 17f)
        val label = addText("Prompt", 15f)
        prompt = EditText(this).apply {
            id = R.id.prompt
            hint = "the cat the"
            setSingleLine()
            filters = arrayOf(InputFilter.LengthFilter(4096))
            setTextColor(ink)
        }
        label.labelFor = prompt.id
        column.addView(prompt)
        val sample = addText("Try words from the model: the, cat, sat, mat, and, took, nap.", 14f)
        sample.setTextIsSelectable(true)
        predict = Button(this).apply {
            id = R.id.predict
            text = "Predict"
            setOnClickListener { submit() }
        }
        column.addView(predict)
        result = addText("", 22f).apply {
            id = R.id.prediction
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
            setTextIsSelectable(true)
        }
        setContentView(ScrollView(this).apply {
            setBackgroundColor(background)
            isFillViewport = true
            addView(column)
        })
    }

    private fun submit() {
        val text = prompt.text.toString()
        val context = applicationContext
        predict.isEnabled = false
        result.text = "Predicting…"
        getSystemService(InputMethodManager::class.java).hideSoftInputFromWindow(prompt.windowToken, 0)
        worker.execute {
            val response = try {
                NativeModel.predict(NativeModel.checkpoint(context), text)
            } catch (_: IOException) {
                NativeModel.Reply(null, "checkpoint_unavailable")
            }
            runOnUiThread {
                if (!isDestroyed && !isFinishing) {
                    val id = response.id
                    result.text = if (id != null) "${response.message} (ID $id)" else when (response.message) {
                        "empty_prompt" -> "Enter a prompt to get a prediction."
                        "prompt_too_long" -> "Use six words or fewer."
                        "input_too_large" -> "Use a shorter prompt (up to 4 KiB)."
                        "invalid_prompt_encoding" -> "The prompt contains an unsupported character."
                        else -> "Could not run the model (${response.message})."
                    }
                    predict.isEnabled = true
                }
            }
        }
    }

    override fun onDestroy() {
        worker.shutdownNow()
        super.onDestroy()
    }
}
