package me.veilsu.manager.ui.screen.home

import android.content.Context
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.core.content.pm.PackageInfoCompat
import me.veilsu.manager.Natives
import me.veilsu.manager.Natives.isManager
import me.veilsu.manager.ui.util.getSuSFSStatus
import me.veilsu.manager.ui.util.getSuSFSVersion
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray

data class ManagerVersion(
    val versionName: String,
    val versionCode: Long
)

data class SystemInfo(
    val kernelVersion: String,
    val managerVersion: String,
    val deviceModel: String,
    val kernelFullVersion: String?,
    val fingerprint: String,
    val selinuxStatus: String,
    val seccompStatus: Int,
    // Real installed Zygisk provider (e.g. "Zygisk Next 1.5.3"), or the
    // localised "not installed" text; null when there is no manager/root to ask.
    val zygiskImplementation: String? = null,
)

/**
 * Identify the installed Zygisk implementation from the module list ksud
 * already reported — no extra root call, no hardcoded name or version.
 * `zygisk_provider` / `zygisk_running` come from `ksud module list`, which
 * reads the real module.prop id, name and version and checks the provider
 * daemon in /proc. Running first, then enabled-but-waiting-for-reboot,
 * then disabled; nothing installed reports "not installed".
 */
fun getZygiskImplementation(
    modulesJson: String?,
    notInstalledText: String,
    disabledText: String,
    rebootRequiredText: String,
): String {
    return runCatching {
        val array = org.json.JSONArray(modulesJson ?: return notInstalledText)
        val providers = mutableListOf<org.json.JSONObject>()
        for (i in 0 until array.length()) {
            val obj = array.getJSONObject(i)
            val isProvider = (obj.optInt("zygisk_provider") != 0) || obj.optBoolean("zygisk_provider")
            if (isProvider) {
                providers.add(obj)
            }
        }

        if (providers.isEmpty()) {
            return notInstalledText
        }

        fun displayName(obj: org.json.JSONObject): String =
            obj.optString("name").takeIf { it.isNotBlank() } ?: obj.getString("id")

        // 1. A provider whose daemon is actively running.
        val runningProvider = providers.firstOrNull {
            (it.optInt("zygisk_running") != 0) || it.optBoolean("zygisk_running")
        }
        if (runningProvider != null) {
            val name = displayName(runningProvider)
            val version = runningProvider.optString("version").takeIf { it.isNotBlank() }
            return listOfNotNull(name, version).joinToString(" ")
        }

        // 2. None running: an enabled provider is waiting for the next boot.
        val enabledProviders = providers.filter {
            it.optBoolean("enabled", false) && !it.optBoolean("remove", false)
        }
        if (enabledProviders.isNotEmpty()) {
            val names = enabledProviders.joinToString(", ") { displayName(it) }
            return "$names ($rebootRequiredText)"
        }

        // 3. Every installed provider is disabled.
        val names = providers.joinToString(", ") { displayName(it) }
        return "$names ($disabledText)"
    }.getOrDefault(notInstalledText)
}

fun getHomeModuleCount(modulesJson: String): Int =
    runCatching { Json.parseToJsonElement(modulesJson).jsonArray.size }.getOrDefault(0)


fun getManagerVersion(context: Context): ManagerVersion {
    val packageInfo = context.packageManager.getPackageInfo(context.packageName, 0)!!
    val versionCode = PackageInfoCompat.getLongVersionCode(packageInfo)
    return ManagerVersion(
        versionName = packageInfo.versionName!!,
        versionCode = versionCode
    )
}

enum class SusfsStatus {
    Idle, Supported, Unsupported, Error
}

data class SusfsInfoState(
    val status: SusfsStatus = SusfsStatus.Idle,
    val detail: String = "",
)

@Composable
fun rememberSusfsInfo(
    manualHookLabel: String,
    inlineHookLabel: String,
): SusfsInfoState {
    return remember(manualHookLabel, inlineHookLabel) {
        runCatching {
            val supported = getSuSFSStatus().equals("true", ignoreCase = true)
            if (supported) {
                val version = getSuSFSVersion().trim()
                val hookLabel = when (val type = Natives.getHookType()) {
                    "Manual" -> manualHookLabel
                    "Inline" -> inlineHookLabel
                    else -> type
                }.takeIf { it.isNotBlank() }?.let { "($it)" }.orEmpty()
                SusfsInfoState(
                    status = SusfsStatus.Supported,
                    detail = listOf(version, hookLabel)
                        .filter { it.isNotBlank() }
                        .joinToString(" ")
                )
            } else {
                SusfsInfoState(
                    status = SusfsStatus.Unsupported,
                    detail = ""
                )
            }
        }.getOrElse {
            SusfsInfoState(status = SusfsStatus.Error)
        }
    }
}

@Composable
fun rememberHookTypeLabel(
    manualHookText: String,
    inlineHookText: String,
    tracepointHookText: String,
    unknownHookText: String,
): String? {
    return remember(manualHookText, inlineHookText, tracepointHookText, unknownHookText) {
        if (!isManager) return@remember null
        val rawType = runCatching { Natives.getHookType() }.getOrNull() ?: return@remember null
        when (rawType) {
            "Manual" -> manualHookText
            "Tracepoint" -> tracepointHookText
            else -> rawType.ifBlank { unknownHookText }
        }
    }
}
