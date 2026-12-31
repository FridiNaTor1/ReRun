package org.rerun.game;

import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.os.ParcelFileDescriptor;
import android.widget.Toast;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import javax.net.ssl.HttpsURLConnection;
import org.libsdl.app.SDLActivity;

public final class LauncherActivity extends SDLActivity {
    private static final int OPEN = 1, GAME = 2, FOLDER = 3;
    private final ExecutorService files = Executors.newSingleThreadExecutor();
    private volatile boolean playing, destroyed;
    private boolean touched;
    private volatile String selection;
    private ParcelFileDescriptor held;
    private File cached;

    @Override protected String[] getLibraries() {
        return new String[] {"SDL2", "rerun-launcher"};
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && !mBrokenLibraries) setWindowStyle(true);
    }

    @Override public boolean dispatchTouchEvent(android.view.MotionEvent event) {
        if (event.getActionMasked() == android.view.MotionEvent.ACTION_DOWN) touched = true;
        return super.dispatchTouchEvent(event);
    }

    @Override public boolean dispatchKeyEvent(android.view.KeyEvent event) {
        if (event.getAction() == android.view.KeyEvent.ACTION_DOWN) touched = false;
        return super.dispatchKeyEvent(event);
    }

    // Called by the launcher's SDL thread. Each activity has its own SDL state.
    public void play(String folder, String later) {
        playing = true;
        files.execute(this::releaseDisc);
        runOnUiThread(() -> startActivityForResult(
            new Intent(this, GameActivity.class).putExtra("data", folder).putExtra("later", later)
                .putExtra("touch", touched), GAME));
    }

    public boolean playing() { return playing; }

    public void chooseDisc(boolean folder) {
        selection = null;
        runOnUiThread(() -> {
            if (folder) {
                startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER);
                return;
            }
            Intent open = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE);
            startActivityForResult(open.setType("*/*"), OPEN);
        });
    }

    // A report, for the program that the player chooses in the system's share menu
    public void share(String report) {
        runOnUiThread(() -> startActivity(ReportProvider.share(new File(report))));
    }

    // null while choosing, empty on cancellation. The launcher may reopen the file to install it.
    public String disc() { return selection; }

    // Called by the launcher's worker. The first byte is 1 before a page, 0 before the name of a reason.
    public byte[] get(String address, boolean api, boolean secure, String agent, int most) {
        String why = "net_unreachable";
        HttpURLConnection line = null;
        try {
            line = (HttpURLConnection) new URL(address).openConnection();  // never goes from https to http by itself
            if (secure && !(line instanceof HttpsURLConnection)) throw new IOException();
            line.setConnectTimeout(10000);
            line.setReadTimeout(30000);
            line.setRequestProperty("User-Agent", agent);
            if (api) line.setRequestProperty("Accept", "application/vnd.github+json");
            if (line.getResponseCode() != HttpURLConnection.HTTP_OK) {
                why = "net_refused";
                throw new IOException();
            }
            why = "net_interrupted";
            ByteArrayOutputStream page = new ByteArrayOutputStream();
            page.write(1);
            byte[] part = new byte[16384];
            try (InputStream in = line.getInputStream()) {
                for (int n; (n = in.read(part)) >= 0;) {
                    page.write(part, 0, n);
                    if (page.size() - 1 > most) {
                        why = "net_too_large";
                        throw new IOException();
                    }
                }
            }
            return page.toByteArray();
        } catch (IOException | RuntimeException e) {
            if (e instanceof SocketTimeoutException) why = "net_timeout";
            return ('\0' + why).getBytes(StandardCharsets.US_ASCII);
        } finally {
            if (line != null) line.disconnect();
        }
    }

    @Override protected void onActivityResult(int request, int result, Intent answer) {
        super.onActivityResult(request, result, answer);
        if (request == GAME) playing = false;
        if (request != OPEN && request != FOLDER) return;
        if (result != RESULT_OK || answer == null || answer.getData() == null) {
            selection = "";
            return;
        }
        Uri source = answer.getData();
        files.execute(() -> {
            try {
                selection = openDisc(request == FOLDER ? hdArchive(source) : source);
            } catch (IOException | SecurityException | IllegalArgumentException e) {
                releaseDisc();
                selection = "";
                if (!destroyed) runOnUiThread(() -> Toast.makeText(this, e.getMessage(), Toast.LENGTH_LONG).show());
            }
        });
    }

    // Only look for the archive in the selected directory or its USRDIR child.
    // Never turn a provider's document name into a local path.
    private Uri hdArchive(Uri tree) throws IOException {
        String parent = DocumentsContract.getTreeDocumentId(tree);
        String[] columns = {Document.COLUMN_DISPLAY_NAME, Document.COLUMN_DOCUMENT_ID, Document.COLUMN_MIME_TYPE};
        for (int depth = 0; depth < 2 && parent != null; depth++) {
            Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, parent);
            parent = null;
            try (Cursor files = getContentResolver().query(children, columns, null, null, null)) {
                if (files == null) break;
                while (files.moveToNext()) {
                    String name = files.getString(0), id = files.getString(1);
                    if (Document.MIME_TYPE_DIR.equals(files.getString(2))) {
                        if ("USRDIR".equalsIgnoreCase(name)) parent = id;
                    } else if ("CELDAMAGE.DPK".equalsIgnoreCase(name)) {
                        return DocumentsContract.buildDocumentUriUsingTree(tree, id);
                    }
                }
            }
        }
        throw new IOException("USRDIR/CELDAMAGE.DPK");
    }

    private void releaseDisc() {
        if (held != null) {
            try { held.close(); } catch (IOException ignored) {}
            held = null;
        }
        if (cached != null) {
            cached.delete();
            cached = null;
        }
    }

    private String openDisc(Uri source) throws IOException {
        releaseDisc();
        if (destroyed) return "";
        held = getContentResolver().openFileDescriptor(source, "r");
        if (held == null) throw new IOException("No file returned.");
        File direct = new File("/proc/self/fd/" + held.getFd());
        if (direct.isFile() && direct.canRead() && direct.length() > 0) return direct.getPath();
        // Some providers give us a pipe. The disc reader needs to seek.
        cached = File.createTempFile("disc-", ".iso", getCacheDir());
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(held);
             FileOutputStream out = new FileOutputStream(cached)) {
            held = null;
            byte[] buffer = new byte[65536];
            for (int n; (n = in.read(buffer)) >= 0;) {
                if (destroyed) return "";
                out.write(buffer, 0, n);
            }
        }
        return cached.getPath();
    }

    @Override protected void onDestroy() {
        destroyed = true;
        super.onDestroy();
        files.execute(this::releaseDisc);
        files.shutdown();
    }
}
