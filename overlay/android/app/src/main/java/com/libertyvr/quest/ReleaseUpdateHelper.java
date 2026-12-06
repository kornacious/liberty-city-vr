package com.libertyvr.quest;

import java.net.HttpURLConnection;
import java.net.URL;

public final class ReleaseUpdateHelper {
    private static final String LATEST_RELEASE_URL =
        "https://github.com/kornacious/liberty-city-vr/releases/latest";

    private ReleaseUpdateHelper() {}

    public static String fetchLatestReleaseLocation() {
        HttpURLConnection connection = null;
        try {
            URL url = new URL(LATEST_RELEASE_URL);
            connection = (HttpURLConnection) url.openConnection();
            connection.setInstanceFollowRedirects(false);
            connection.setRequestMethod("HEAD");
            connection.setConnectTimeout(4000);
            connection.setReadTimeout(4000);
            connection.setUseCaches(false);
            int code = connection.getResponseCode();
            if (code >= 300 && code < 400) {
                return connection.getHeaderField("Location");
            }
            return null;
        } catch (Throwable ignored) {
            return null;
        } finally {
            if (connection != null) {
                connection.disconnect();
            }
        }
    }
}
