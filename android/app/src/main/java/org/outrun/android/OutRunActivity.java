package org.outrun.android;

import android.os.Bundle;
import android.view.WindowManager;
import org.libsdl.app.SDLActivity;

// The game is libmain.so (android/CMakeLists.txt), started by SDL's activity.
public class OutRunActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL2", "main" };
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }
}
