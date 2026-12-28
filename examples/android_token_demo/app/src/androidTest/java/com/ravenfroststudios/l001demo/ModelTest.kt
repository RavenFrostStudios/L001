// L001 - Created by RavenFrostStudios.
package com.ravenfroststudios.l001demo

import android.content.Context
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

@RunWith(AndroidJUnit4::class)
class ModelTest {
    private val context: Context = InstrumentationRegistry.getInstrumentation().targetContext

    @Test fun predictsThreeDesktopCases() {
        val weights = NativeModel.checkpoint(context)
        assertEquals(NativeModel.Reply(2, "cat"), NativeModel.predict(weights, "  the  "))
        assertEquals(NativeModel.Reply(4, "mat"), NativeModel.predict(weights, "the   cat   the"))
        assertEquals(NativeModel.Reply(7, "nap"), NativeModel.predict(weights, "the cat the mat and took"))
    }

    @Test fun rejectsInvalidInputAndRecovers() {
        val weights = NativeModel.checkpoint(context)
        val bad = listOf(
            "" to "empty_prompt",
            "   " to "empty_prompt",
            "the cat the mat and took nap" to "prompt_too_long",
            "the\u0000cat" to "invalid_prompt_encoding",
            "é".repeat(2049) to "input_too_large",
        )
        for ((prompt, error) in bad) {
            assertEquals(NativeModel.Reply(null, error), NativeModel.predict(weights, prompt))
        }
        val raw = NativeModel.predictBytes(weights.absolutePath.encodeToByteArray(), byteArrayOf(-1))
        assertEquals(NativeModel.Reply(null, "invalid_prompt_encoding"), NativeModel.decode(raw))
        assertEquals(NativeModel.predict(weights, "café"), NativeModel.predict(weights, "🦊"))
        assertEquals(NativeModel.Reply(2, "cat"), NativeModel.predict(weights, "the"))
    }

    @Test fun checksCheckpointParsingAndRecovers() {
        val weights = NativeModel.checkpoint(context)
        val corrupt = File.createTempFile("checkpoint-", ".json", context.cacheDir)
        try {
            corrupt.writeText("{")
            assertEquals(NativeModel.Reply(null, "json_parse_failed"), NativeModel.predict(corrupt, "the"))
            corrupt.writeText(weights.readText().replace(Regex("\"n_heads\"\\s*:\\s*2"), "\"n_heads\":1"))
            assertEquals(NativeModel.Reply(null, "incompatible_n_heads"), NativeModel.predict(corrupt, "the"))
            assertEquals(NativeModel.Reply(2, "cat"), NativeModel.predict(weights, "the"))
        } finally {
            corrupt.delete()
        }
    }
}
