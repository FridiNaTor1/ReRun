package org.rerun.game;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileNotFoundException;

// The reports of the launcher (launcher/core/report.h) for another program. Only the one that the player has chosen in the system's
// share menu may read, only the report that was shared, and only until it is done. The app's other files have no address here.
public final class ReportProvider extends ContentProvider {
    private static final String NAME = "ReRun-report-[0-9-]+\\.zip", TYPE = "application/zip";

    static Intent share(File report) {
        Uri address = new Uri.Builder().scheme("content").authority("org.rerun.game.report").appendPath(report.getName()).build();
        Intent send = new Intent(Intent.ACTION_SEND).setType(TYPE).putExtra(Intent.EXTRA_STREAM, address)
            .putExtra(Intent.EXTRA_SUBJECT, report.getName()).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        send.setClipData(android.content.ClipData.newRawUri(report.getName(), address));
        return Intent.createChooser(send, null);
    }

    private File file(Uri address) throws FileNotFoundException {
        Context context = getContext();
        String name = address.getPathSegments().size() == 1 ? address.getLastPathSegment() : null;
        if (context == null || name == null || !name.matches(NAME)) throw new FileNotFoundException();
        File report = new File(new File(context.getFilesDir(), "reports"), name);
        if (!report.isFile()) throw new FileNotFoundException();
        return report;
    }

    @Override public boolean onCreate() { return true; }

    @Override public String getType(Uri address) { return TYPE; }

    @Override public ParcelFileDescriptor openFile(Uri address, String mode) throws FileNotFoundException {
        if (!"r".equals(mode)) throw new SecurityException();
        return ParcelFileDescriptor.open(file(address), ParcelFileDescriptor.MODE_READ_ONLY);
    }

    @Override public Cursor query(Uri address, String[] columns, String where, String[] values, String order) {
        if (columns == null) columns = new String[] {OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE};
        MatrixCursor out = new MatrixCursor(columns);
        try {
            File report = file(address);
            MatrixCursor.RowBuilder row = out.newRow();
            for (String column : columns)
                row.add(OpenableColumns.DISPLAY_NAME.equals(column) ? report.getName() : OpenableColumns.SIZE.equals(column) ? (Object) report.length() : null);
        } catch (FileNotFoundException none) {
            return out;
        }
        return out;
    }

    @Override public Uri insert(Uri address, ContentValues values) { throw new UnsupportedOperationException(); }

    @Override public int delete(Uri address, String where, String[] values) { throw new UnsupportedOperationException(); }

    @Override public int update(Uri address, ContentValues values, String where, String[] more) { throw new UnsupportedOperationException(); }
}
