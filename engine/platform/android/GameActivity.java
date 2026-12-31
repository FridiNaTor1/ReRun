package org.rerun.game;

import android.content.pm.ApplicationInfo;
import java.util.ArrayList;
import java.util.Arrays;
import org.libsdl.app.SDLActivity;

public final class GameActivity extends SDLActivity {
    @Override protected String[] getLibraries() {
        return new String[] {"SDL2", "rerun"};
    }

    @Override protected String[] getArguments() {
        String data = getIntent().getStringExtra("data");
        ArrayList<String> args = new ArrayList<>(Arrays.asList("--data", data, "--online"));
        String later = getIntent().getStringExtra("later");
        if (later != null && !later.isEmpty()) {
            args.add("--later");
            args.add(later);
        }
        if (getIntent().getBooleanExtra("touch", false)) args.add("--touch");
        // A debug build takes more of them from whoever starts this activity, which only adb as root can: private servers, --hidden
        String more = getIntent().getStringExtra("arguments");  // one a line
        if (more != null && (getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0) args.addAll(Arrays.asList(more.split("\n")));
        return args.toArray(new String[0]);
    }

    // The process ends with the game, as everywhere else. Android would keep it for the next start, with the window, the graphics and all
    // that a game leaves behind which has ended on an error. SDL calls this when the game's own thread is through; onDestroy may come
    // seconds later, when the player has started the next one already
    @Override public void finish() {
        super.finish();
        if (mSDLThread == null) android.os.Process.killProcess(android.os.Process.myPid());
    }

    // The system closes it: super waits for that thread
    @Override protected void onDestroy() {
        super.onDestroy();
        android.os.Process.killProcess(android.os.Process.myPid());
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && !mBrokenLibraries) setWindowStyle(true);
    }
}
