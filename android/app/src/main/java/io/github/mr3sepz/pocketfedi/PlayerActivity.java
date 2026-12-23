package io.github.mr3sepz.pocketfedi;

import android.app.Activity;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.annotation.OptIn;
import androidx.media3.common.AudioAttributes;
import androidx.media3.common.C;
import androidx.media3.common.MediaItem;
import androidx.media3.common.PlaybackException;
import androidx.media3.common.Player;
import androidx.media3.common.util.UnstableApi;
import androidx.media3.exoplayer.ExoPlayer;
import androidx.media3.ui.PlayerView;

import java.io.File;

/** Plays videos, GIF-like clips and audio (MP4, WebM, HLS). */
@OptIn(markerClass = UnstableApi.class)
public class PlayerActivity extends Activity {
    private ExoPlayer player;
    private PlayerView view;
    private String url;
    private long position;
    private FrameLayout root;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        url = getIntent().getStringExtra("url");
        if (url == null || url.isEmpty()) {
            finish();
            return;
        }
        if (state != null) position = state.getLong("pos");
        root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        view = new PlayerView(this);
        view.setShowBuffering(PlayerView.SHOW_BUFFERING_ALWAYS);
        view.setShowNextButton(false);
        view.setShowPreviousButton(false);
        view.setContentDescription("Video");
        root.addView(view, new FrameLayout.LayoutParams(-1, -1));
        TextView close = Ui.text(this, "\u2715", 24, Color.WHITE);
        close.setContentDescription("Schlie\u00DFen");
        close.setPadding(Ui.dp(this, 20), Ui.dp(this, 14), Ui.dp(this, 20), Ui.dp(this, 14));
        close.setShadowLayer(6, 0, 0, Color.BLACK);
        close.setOnClickListener(v -> finish());
        FrameLayout.LayoutParams cp = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START);
        cp.topMargin = Ui.dp(this, 28);
        root.addView(close, cp);
        setContentView(root);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (Build.VERSION.SDK_INT >= 30) {
            getWindow().setDecorFitsSystemWindows(false);
            WindowInsetsController c = getWindow().getDecorView().getWindowInsetsController();
            if (c != null) {
                c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                c.hide(WindowInsets.Type.systemBars());
            }
        }
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (view == null) return;
        boolean loop = getIntent().getBooleanExtra("loop", false);
        player = new ExoPlayer.Builder(this).build();
        player.setAudioAttributes(new AudioAttributes.Builder().setUsage(C.USAGE_MEDIA).setContentType(C.AUDIO_CONTENT_TYPE_MOVIE).build(), !loop);
        player.setHandleAudioBecomingNoisy(true); // headphones pulled out: pause
        if (loop) {
            player.setRepeatMode(Player.REPEAT_MODE_ONE);
            player.setVolume(0);
        }
        player.addListener(new Player.Listener() {
            @Override
            public void onPlayerError(PlaybackException e) {
                showError(e);
            }
        });
        view.setPlayer(player);
        Uri u = url.startsWith("/") ? Uri.fromFile(new File(url)) : Uri.parse(url);
        player.setMediaItem(MediaItem.fromUri(u));
        player.seekTo(position);
        player.prepare();
        player.play();
    }

    private void showError(PlaybackException e) {
        LinearLayout box = Ui.column(this);
        box.setGravity(Gravity.CENTER);
        box.setBackgroundColor(0xCC000000);
        TextView t = Ui.text(this, "Das Video l\u00E4sst sich nicht abspielen.\n" + e.getErrorCodeName(), 16, Color.WHITE);
        t.setGravity(Gravity.CENTER);
        t.setPadding(0, 0, 0, Ui.dp(this, 16));
        box.addView(t);
        if (url.startsWith("http")) box.addView(Ui.button(this, "Im Browser \u00F6ffnen", true, () -> MainActivity.openUrl(this, url)), Ui.lp(-2, -2, 0));
        root.addView(box, 1, new FrameLayout.LayoutParams(-1, -1));
    }

    @Override
    protected void onStop() {
        super.onStop();
        if (player != null) {
            position = player.getCurrentPosition();
            player.release();
            player = null;
        }
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putLong("pos", player != null ? player.getCurrentPosition() : position);
    }
}
