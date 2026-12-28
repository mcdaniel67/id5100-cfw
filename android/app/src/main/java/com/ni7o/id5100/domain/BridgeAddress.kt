package com.ni7o.id5100.domain

import okhttp3.HttpUrl
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull

private const val HTTP_PORT = 80

/**
 * What the operator typed, as `host` or `host:port`; null when it is not an address. The bridge speaks
 * plain HTTP only, so https and anything after the host are refused rather than quietly changed.
 */
fun bridgeAddress(typed: String): String? {
    val text = typed.trim().removeSuffix("/")
    val url = (if ("://" in text) text else "http://$text").toHttpUrlOrNull()
    val plain = url != null && url.scheme == "http" && url.encodedPath == "/" &&
        url.query == null && url.fragment == null && url.username.isEmpty() && url.password.isEmpty()
    if (url == null || !plain) return null
    val host = if (':' in url.host) "[${url.host}]" else url.host
    return if (url.port == HTTP_PORT) host else "$host:${url.port}"
}

fun bridgeUrl(address: String): HttpUrl = requireNotNull("http://$address/".toHttpUrlOrNull()) { "not normalized" }
