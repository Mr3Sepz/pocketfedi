package io.github.mr3sepz.pocketfedi;

import android.content.Context;
import android.content.SharedPreferences;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;

/** Unsent posts, kept until they are sent. */
final class Drafts {
    static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences("drafts", Context.MODE_PRIVATE);
    }

    static File dir(Context c) {
        File d = new File(c.getFilesDir(), "drafts");
        d.mkdirs();
        return d;
    }

    static JSONObject get(Context c, String key) {
        try {
            String s = prefs(c).getString(key, null);
            return s == null ? null : new JSONObject(s);
        } catch (JSONException e) {
            return null;
        }
    }

    static void put(Context c, String key, JSONObject o) {
        prefs(c).edit().putString(key, o.toString()).apply();
    }

    static void remove(Context c, String key) {
        JSONObject o = get(c, key);
        JSONArray im = o == null ? null : o.optJSONArray("media");
        for (int i = 0; im != null && i < im.length(); i++) new File(im.optJSONObject(i).optString("path")).delete();
        prefs(c).edit().remove(key).apply();
    }

    private Drafts() {}
}
