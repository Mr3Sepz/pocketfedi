package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

/** Receives pocketfedi://oauth?code=... from the browser and hands it on. */
public class OAuthActivity extends Activity {
    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        Intent in = getIntent();
        if (in != null && in.getData() != null) {
            startActivity(new Intent(this, MainActivity.class).putExtra("oauth", in.getData().toString())
                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP));
        }
        finish();
    }
}
