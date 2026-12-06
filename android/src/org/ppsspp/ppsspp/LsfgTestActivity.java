// Copyright (c) 2012- PPSSPP Project.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 3.0 or later versions.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.

package org.ppsspp.ppsspp;

import android.app.Application;
import android.content.Intent;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.activity.ComponentActivity;
import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.contract.ActivityResultContracts;
import androidx.lifecycle.AndroidViewModel;
import androidx.lifecycle.MutableLiveData;
import androidx.lifecycle.ViewModelProvider;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

public class LsfgTestActivity extends ComponentActivity {
	private static native String validateDLL(String path) throws IOException;
	private static native String runProbe(String path, String directory, int outputs);
	private TestModel model;

	public static class DiagnosticActivity extends LsfgTestActivity {}

	@Override
	public void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		boolean importOnly = !BuildConfig.LSFG_PROBE || getIntent().getBooleanExtra("import_only", false);
		LinearLayout layout = new LinearLayout(this);
		layout.setOrientation(LinearLayout.VERTICAL);
		int padding = (int) (16 * getResources().getDisplayMetrics().density);
		layout.setPadding(padding, padding, padding, padding);
		TextView instructions = new TextView(this);
		instructions.setText(importOnly ? "" : "ARM64 LSFG compatibility test\nThis first probe accepts the offline-verified Lossless Scaling 3.2.2 FP32 shader set. Select Lossless.dll, then run ×2 or ×3. The standalone buttons test GPU computation. Game test builds use fixed x2 in Graphics settings. Enable LSFG 120 Hz for 60 FPS games, or disable that option for 30 FPS to 60 Hz. The app requests the matching display mode. Game x3 is deferred. Run diagnostics to repeat ×2 and ×3 twice. Call success checks DLL resources, source uploads, GPU completion and output count. Image differences and jelly artifacts are recorded for visual review. Export before starting another run. After a crash, reopen and export the partial report without rerunning.");
		if (!importOnly) { layout.addView(instructions); }
		if (Build.VERSION.SDK_INT < 30 || !java.util.Arrays.asList(Build.SUPPORTED_ABIS).contains("arm64-v8a")) {
			instructions.append("\nRequires Android 11+ and arm64-v8a.");
			if (importOnly) { layout.addView(instructions); }
			setContentView(layout);
			return;
		}
		try {
			System.loadLibrary("lsfg_probe");
		} catch (UnsatisfiedLinkError e) {
			instructions.append("\nThe frame generation library is unavailable in this APK.");
			if (importOnly) { layout.addView(instructions); }
			setContentView(layout);
			return;
		}
		model = new ViewModelProvider(this).get(TestModel.class);
		model.checkDLL();
		ActivityResultLauncher<Intent> picker = registerForActivityResult(new ActivityResultContracts.StartActivityForResult(), result -> {
			if (result.getResultCode() == RESULT_OK && result.getData() != null && result.getData().getData() != null) {
				model.importDLL(result.getData().getData());
			}
		});
		ActivityResultLauncher<String> export = registerForActivityResult(new ActivityResultContracts.CreateDocument("application/zip"), uri -> {
			if (uri != null) {
				model.export(uri);
			}
		});
		Button select = button(layout, "Select Lossless.dll", () -> {
			Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
			intent.setType("*/*");
			intent.addCategory(Intent.CATEGORY_OPENABLE);
			picker.launch(intent);
		});
		if (importOnly) {
			TextView status = new TextView(this);
			layout.addView(status);
			model.status.observe(this, message -> {
				status.setText(message);
				select.setEnabled(!model.busy.get());
			});
			button(layout, "Return to PPSSPP", this::finish);
			ScrollView scroll = new ScrollView(this);
			scroll.addView(layout);
			setContentView(scroll);
			return;
		}
		Button twice = button(layout, "Run ×2 test (one generated frame)", () -> model.run(1));
		Button triple = button(layout, "Run ×3 test (two generated frames)", () -> model.run(2));
		Button suite = button(layout, "Run diagnostics (×2 and ×3, twice each)", () -> model.run(0));
		Button share = button(layout, "Export report and images", () -> export.launch("ppsspp-lsfg-diagnostic.zip"));
		ActivityResultLauncher<String> gameExport = registerForActivityResult(new ActivityResultContracts.CreateDocument("application/zip"), uri -> {
			if (uri != null) { model.exportGame(uri); }
		});
		button(layout, "Open PPSSPP for game testing", () -> {
			startActivity(new Intent(this, PpssppActivity.class));
			finish();
		});
		Button gameShare = button(layout, "Export game test log", () -> gameExport.launch("ppsspp-lsfg-game.zip"));
		TextView status = new TextView(this);
		status.setTextIsSelectable(true);
		layout.addView(status);
		model.status.observe(this, message -> {
			status.setText(message);
			boolean idle = !model.busy.get();
			select.setEnabled(idle);
			twice.setEnabled(idle && model.dll().isFile());
			triple.setEnabled(idle && model.dll().isFile());
			suite.setEnabled(idle && model.dll().isFile());
			share.setEnabled(idle && model.report().isFile());
			gameShare.setEnabled(idle && new File(getFilesDir(), "lsfg-game.log").isFile());
		});
		ScrollView scroll = new ScrollView(this);
		scroll.addView(layout);
		setContentView(scroll);
	}

	private Button button(LinearLayout layout, String text, Runnable action) {
		Button button = new Button(this);
		button.setText(text);
		button.setOnClickListener(view -> action.run());
		layout.addView(button);
		return button;
	}

	@android.annotation.TargetApi(30)
	public static class TestModel extends AndroidViewModel {
		// One worker per test process also survives finishing and reopening the activity.
		static final MutableLiveData<String> status = new MutableLiveData<>("Not selected");
		static final AtomicBoolean busy = new AtomicBoolean();
		private static final ExecutorService worker = Executors.newSingleThreadExecutor();
		private static String lastImportError;

		public TestModel(Application application) {
			super(application);
		}

		File dll() { return new File(getApplication().getFilesDir(), "Lossless.dll"); }
		File importError() { return new File(getApplication().getFilesDir(), "Lossless.import-error"); }
		File directory() { return new File(getApplication().getFilesDir(), "lsfg-results"); }
		File report() { return new File(directory(), "report.txt"); }

		private void work(String message, Task task) {
			if (!busy.compareAndSet(false, true)) {
				return;
			}
			status.setValue(message);
			worker.execute(() -> {
				String result;
				try {
					result = task.run();
				} catch (Exception e) {
					result = "FAILED: " + e.getMessage();
				}
				String completed = result;
				getApplication().getMainExecutor().execute(() -> {
					busy.set(false);
					status.setValue(completed);
				});
			});
		}

		void checkDLL() {
			work("Checking Lossless.dll…", () -> {
				if (lastImportError != null) { return "Invalid DLL: " + lastImportError; }
				if (importError().exists()) {
					return "Invalid DLL: " + new String(Files.readAllBytes(importError().toPath()), StandardCharsets.UTF_8);
				}
				if (!dll().isFile()) { return "Not selected"; }
				validateDLL(dll().getAbsolutePath());
				return "Selected";
			});
		}

		void importDLL(Uri uri) {
			work("Importing and validating DLL…", () -> {
				File temporary = new File(getApplication().getFilesDir(), "Lossless.pending");
				try {
					try (InputStream in = getApplication().getContentResolver().openInputStream(uri);
							OutputStream out = new FileOutputStream(temporary)) {
						if (in == null) { throw new IOException("Unable to open selected document"); }
						byte[] buffer = new byte[65536];
						int total = 0;
						int size;
						while ((size = in.read(buffer)) != -1) {
							total += size;
							if (total > 32 * 1024 * 1024) { throw new IOException("DLL exceeds 32 MiB"); }
							out.write(buffer, 0, size);
						}
					}
					validateDLL(temporary.getAbsolutePath());
					Files.move(temporary.toPath(), dll().toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
					Files.deleteIfExists(importError().toPath());
					lastImportError = null;
					return "Selected";
				} catch (Exception e) {
					lastImportError = e.getMessage() == null ? "Import failed" : e.getMessage();
					Files.write(importError().toPath(), lastImportError.getBytes(StandardCharsets.UTF_8));
					throw e;
				} finally {
					Files.deleteIfExists(temporary.toPath());
				}
			});
		}

		void run(int outputs) {
			work("Running GPU diagnostics…", () -> {
				if (!directory().isDirectory() && !directory().mkdirs()) { throw new IOException("Unable to create results directory"); }
				File[] old = directory().listFiles();
				if (old == null) { throw new IOException("Unable to read results directory"); }
				for (File file : old) { deleteResult(file); }
				StringBuilder result = new StringBuilder("APK: " + BuildConfig.VERSION_NAME + " (" + BuildConfig.VERSION_CODE + ")"
					+ "\nPackage: " + getApplication().getPackageName() + "\nStarted UTC: " + java.time.Instant.now()
					+ "\nABI: " + java.util.Arrays.toString(Build.SUPPORTED_ABIS) + "\nAndroid: " + Build.VERSION.RELEASE
					+ " (API " + Build.VERSION.SDK_INT + ")\nDevice: " + Build.MANUFACTURER + " " + Build.MODEL
					+ "\nHardware: " + Build.HARDWARE + "; board: " + Build.BOARD + "\nOS build: " + Build.FINGERPRINT
					+ "\nDLL SHA-256: " + hash(dll()) + "\n");
				writeReport(report(), result.toString());
				int[] counts = outputs == 0 ? new int[] {1, 2, 1, 2} : new int[] {outputs};
				result.append("Planned runs: ").append(counts.length).append('\n');
				writeReport(report(), result.toString());
				int returned = 0;
				try {
					for (int index = 0; index < counts.length; ++index) {
						String name = "x" + (counts[index] + 1) + "-run" + (index / 2 + 1);
						File runDirectory = new File(directory(), name);
						if (!runDirectory.mkdir()) { throw new IOException("Unable to create run directory"); }
						File runReport = new File(runDirectory, "report.txt");
						writeReport(runReport, "INCOMPLETE: native probe has not returned; inspect native-report.txt\n");
						result.append("\nRUNNING: ").append(name).append('\n');
						writeReport(report(), result.toString());
						status.postValue("Running " + name + "…");
						String nativeResult = runProbe(dll().getAbsolutePath(), runDirectory.getAbsolutePath(), counts[index]);
						++returned;
						writeReport(runReport, nativeResult);
						String conversion = convertImages(runDirectory);
						result.append("RETURNED: ").append(name).append('\n').append(nativeResult).append(conversion).append('\n');
						writeReport(runReport, nativeResult + conversion);
						writeReport(report(), result.toString());
						if (!nativeResult.contains("Compute completed.")) {
							result.append("INCOMPLETE: remaining runs stopped after native error\n");
							break;
						}
					}
				} catch (Exception e) {
					result.append("FAILED: collection: ").append(e.getMessage()).append('\n');
				}
				result.append("Returned runs: ").append(returned).append('\n');
				writeReport(report(), result.toString());
				return result.toString();
			});
		}

		private static void writeReport(File file, String text) throws IOException {
			Files.write(file.toPath(), text.getBytes(java.nio.charset.StandardCharsets.UTF_8));
		}

		private static void deleteResult(File file) throws IOException {
			if (file.isDirectory()) {
				File[] children = file.listFiles();
				if (children == null) { throw new IOException("Unable to read old results"); }
				for (File child : children) { deleteResult(child); }
			}
			Files.delete(file.toPath());
		}

		private static String convertImages(File directory) throws IOException {
			File[] images = directory.listFiles((dir, name) -> name.endsWith(".rgba"));
			if (images == null) { throw new IOException("Unable to read generated images"); }
			StringBuilder errors = new StringBuilder();
			for (File image : images) {
				try {
					byte[] rgba = Files.readAllBytes(image.toPath());
					if (rgba.length != 512 * 256 * 4) { throw new IOException("Invalid readback size"); }
					int[] pixels = new int[512 * 256];
					for (int i = 0; i < pixels.length; ++i) {
						pixels[i] = (rgba[i * 4 + 3] & 255) << 24 | (rgba[i * 4] & 255) << 16
							| (rgba[i * 4 + 1] & 255) << 8 | (rgba[i * 4 + 2] & 255);
					}
					Bitmap bitmap = Bitmap.createBitmap(pixels, 512, 256, Bitmap.Config.ARGB_8888);
					try (OutputStream out = new FileOutputStream(new File(directory, image.getName().replace(".rgba", ".png")))) {
						if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) { throw new IOException("PNG export failed"); }
					} finally { bitmap.recycle(); }
				} catch (IOException e) {
					errors.append("FAILED: PNG ").append(image.getName()).append(": ").append(e.getMessage()).append('\n');
				}
			}
			return errors.toString();
		}

		void export(Uri uri) {
			work("Exporting test results…", () -> {
				try (OutputStream stream = getApplication().getContentResolver().openOutputStream(uri, "wt")) {
					if (stream == null) { throw new IOException("Unable to open export document"); }
					try (ZipOutputStream zip = new ZipOutputStream(stream)) {
						File[] files = directory().listFiles();
						if (files == null) { throw new IOException("No test results"); }
						for (File file : files) {
							addToZip(zip, file, file.getName());
						}
					}
				}
				return "Report and images exported.\n" + new String(Files.readAllBytes(report().toPath()), java.nio.charset.StandardCharsets.UTF_8);
			});
		}

		void exportGame(Uri uri) {
			work("Exporting game test log…", () -> {
				File log = new File(getApplication().getFilesDir(), "lsfg-game.log");
				try (OutputStream stream = getApplication().getContentResolver().openOutputStream(uri, "wt")) {
					if (stream == null) { throw new IOException("Unable to open export document"); }
					try (ZipOutputStream zip = new ZipOutputStream(stream)) {
						addToZip(zip, log, log.getName());
						zip.putNextEntry(new ZipEntry("device.txt"));
						android.content.pm.PackageInfo info = getApplication().getPackageManager().getPackageInfo(getApplication().getPackageName(), 0);
						String device = Build.MANUFACTURER + " " + Build.MODEL + "\nAndroid " + Build.VERSION.RELEASE +
							" API " + Build.VERSION.SDK_INT + "\nAPK " + info.versionName + " (" + info.getLongVersionCode() + ")\n";
						zip.write(device.getBytes(java.nio.charset.StandardCharsets.UTF_8));
						zip.closeEntry();
					}
				}
				return "Game log exported. Return this ZIP with the game name and test observations.";
			});
		}

		private static void addToZip(ZipOutputStream zip, File file, String name) throws IOException {
			if (file.isDirectory()) {
				File[] children = file.listFiles();
				if (children == null) { throw new IOException("Unable to read result files"); }
				for (File child : children) { addToZip(zip, child, name + "/" + child.getName()); }
				return;
			}
			zip.putNextEntry(new ZipEntry(name));
			Files.copy(file.toPath(), zip);
			zip.closeEntry();
		}

		private static String hash(File file) throws Exception {
			MessageDigest digest = MessageDigest.getInstance("SHA-256");
			try (InputStream stream = new FileInputStream(file)) {
				byte[] buffer = new byte[65536];
				int size;
				while ((size = stream.read(buffer)) != -1) { digest.update(buffer, 0, size); }
			}
			StringBuilder result = new StringBuilder();
			for (byte value : digest.digest()) { result.append(String.format(java.util.Locale.ROOT, "%02x", value & 255)); }
			return result.toString();
		}

		private interface Task { String run() throws Exception; }
	}
}
