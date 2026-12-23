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

    // Quitting ends the process. Android would keep it for the next launch, and the game cannot
    // start twice in one: its state is global (the second start crashed back to the launcher).
    @Override
    protected void onDestroy() {
        final boolean quit = isFinishing();
        super.onDestroy();
        if (quit) System.exit(0);
    }
}
