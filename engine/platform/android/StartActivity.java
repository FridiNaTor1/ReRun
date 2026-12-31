package org.rerun.game;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;

// A second launch from the home screen must not initialise SDL over the running launcher.
public final class StartActivity extends Activity {
    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (isTaskRoot()) startActivity(new Intent(this, LauncherActivity.class));
        finish();
    }
}
