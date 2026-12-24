package com.killersheaven.thegrid;

import org.libsdl.app.SDLActivity;

/** SDL's activity runs libmain.so (host/ and the lifted game code). */
public class GridActivity extends SDLActivity {
    @Override
    protected void onDestroy() {
        super.onDestroy();
        // the C++ side starts from fresh globals, so the next start needs a new process
        System.exit(0);
    }
}
