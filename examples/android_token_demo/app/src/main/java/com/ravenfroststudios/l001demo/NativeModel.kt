// L001 - Created by RavenFrostStudios.
package com.ravenfroststudios.l001demo

import android.content.Context
import java.io.File
import java.io.IOException
import java.security.MessageDigest

internal object NativeModel {
    private const val MAX_BYTES = 4096
    private const val MAX_CHECKPOINT_BYTES = 256 * 1024L
    private const val WEIGHTS = "weights.json"

    init {
        System.loadLibrary("l001_token_demo")
    }

    data class Reply(val id: Int?, val message: String)

    @Synchronized
    fun checkpoint(context: Context): File {
        val sha = context.assets.open("weights.sha256").bufferedReader().use { it.readLine() }
        if (sha == null || !sha.matches(Regex("[0-9a-f]{64}"))) throw IOException("Invalid checkpoint digest")
        val dir = File(context.filesDir, "model")
        if (!dir.mkdirs() && !dir.isDirectory) throw IOException("Could not create model directory")
        val target = File(dir, WEIGHTS)
        if (target.isFile && digest(target) == sha) return target

        // Remove this app's previous interrupted copy, then replace the target atomically.
        val staged = File(dir, "weights.tmp")
        try {
            context.assets.open(WEIGHTS).use { input ->
                staged.outputStream().use { output ->
                    val buffer = ByteArray(8192)
                    var size = 0L
                    while (true) {
                        val count = input.read(buffer)
                        if (count == -1) break
                        size += count
                        if (size > MAX_CHECKPOINT_BYTES) throw IOException("Checkpoint is too large")
                        output.write(buffer, 0, count)
                    }
                    output.fd.sync()
                }
            }
            if (digest(staged) != sha || !staged.renameTo(target)) {
                throw IOException("Could not verify or install checkpoint")
            }
            return target
        } finally {
            staged.delete()
        }
    }

    private fun digest(file: File): String {
        if (file.length() > MAX_CHECKPOINT_BYTES) return ""
        val digest = MessageDigest.getInstance("SHA-256")
        file.inputStream().use { input ->
            val bytes = ByteArray(8192)
            while (true) {
                val count = input.read(bytes)
                if (count == -1) break
                digest.update(bytes, 0, count)
            }
        }
        return digest.digest().joinToString("") { "%02x".format(it) }
    }

    fun predict(path: File, prompt: String): Reply {
        if (prompt.length > MAX_BYTES) return Reply(null, "input_too_large")
        return decode(predictBytes(path.absolutePath.encodeToByteArray(), prompt.encodeToByteArray()))
    }

    internal fun decode(raw: ByteArray?): Reply {
        if (raw == null || raw.size < 3) return Reply(null, "bridge_failure")
        val message = raw.decodeToString(startIndex = 2, throwOnInvalidSequence = true)
        val id = raw[1].toInt()
        return when {
            raw[0].toInt() == 0 && id in 0..7 -> Reply(id, message)
            raw[0].toInt() == 1 && id == 8 -> Reply(null, message)
            else -> Reply(null, "bridge_failure")
        }
    }

    external fun predictBytes(path: ByteArray, prompt: ByteArray): ByteArray?
}
