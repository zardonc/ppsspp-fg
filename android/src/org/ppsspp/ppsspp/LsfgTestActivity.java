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

	@Override
	public void onCreate(Bundle savedInstanceState) {
		super.onCreate(savedInstanceState);
		LinearLayout layout = new LinearLayout(this);
		layout.setOrientation(LinearLayout.VERTICAL);
		int padding = (int) (16 * getResources().getDisplayMetrics().density);
		layout.setPadding(padding, padding, padding, padding);
		TextView instructions = new TextView(this);
		instructions.setText("ARM64 LSFG compatibility test\nThis first probe accepts the offline-verified Lossless Scaling 3.2.2 FP32 shader set. Select Lossless.dll, then run ×2 or ×3. This tests GPU computation; game frame generation is not enabled. Export the report and images after testing.");
		layout.addView(instructions);
		if (Build.VERSION.SDK_INT < 30 || !java.util.Arrays.asList(Build.SUPPORTED_ABIS).contains("arm64-v8a")) {
			instructions.append("\nRequires Android 11+ and arm64-v8a.");
			setContentView(layout);
			return;
		}
		try {
			System.loadLibrary("lsfg_probe");
		} catch (UnsatisfiedLinkError e) {
			instructions.append("\nThis APK does not include the ARM64 probe library.");
			setContentView(layout);
			return;
		}
		model = new ViewModelProvider(this).get(TestModel.class);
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
		Button twice = button(layout, "Run ×2 test (one generated frame)", () -> model.run(1));
		Button triple = button(layout, "Run ×3 test (two generated frames)", () -> model.run(2));
		Button share = button(layout, "Export report and images", () -> export.launch("ppsspp-lsfg-test.zip"));
		TextView status = new TextView(this);
		status.setTextIsSelectable(true);
		layout.addView(status);
		model.status.observe(this, message -> {
			status.setText(message);
			boolean idle = !model.busy.get();
			select.setEnabled(idle);
			twice.setEnabled(idle && model.dll().isFile());
			triple.setEnabled(idle && model.dll().isFile());
			share.setEnabled(idle && model.report().isFile());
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
		static final MutableLiveData<String> status = new MutableLiveData<>("Ready. Select a DLL to validate its resources.");
		static final AtomicBoolean busy = new AtomicBoolean();
		private static final ExecutorService worker = Executors.newSingleThreadExecutor();

		public TestModel(Application application) {
			super(application);
		}

		File dll() { return new File(getApplication().getFilesDir(), "Lossless.dll"); }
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
				busy.set(false);
				status.postValue(result);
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
					String result = validateDLL(temporary.getAbsolutePath());
					Files.move(temporary.toPath(), dll().toPath(), StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
					return result + "\nSHA-256: " + hash(dll()) + "\nReady to run compute tests.";
				} finally {
					Files.deleteIfExists(temporary.toPath());
				}
			});
		}

		void run(int outputs) {
			work("Running GPU test…", () -> {
				if (!directory().isDirectory() && !directory().mkdirs()) { throw new IOException("Unable to create results directory"); }
				File[] old = directory().listFiles();
				if (old == null) { throw new IOException("Unable to read results directory"); }
				for (File file : old) { Files.delete(file.toPath()); }
				String result = "ABI: arm64-v8a\nAndroid: " + Build.VERSION.RELEASE + "\nDevice: " + Build.MANUFACTURER + " " + Build.MODEL
					+ "\nDLL SHA-256: " + hash(dll()) + "\n" + runProbe(dll().getAbsolutePath(), directory().getAbsolutePath(), outputs);
				try (OutputStream out = new FileOutputStream(report())) { out.write(result.getBytes(java.nio.charset.StandardCharsets.UTF_8)); }
				File[] images = directory().listFiles((dir, name) -> name.endsWith(".rgba"));
				if (images == null) { throw new IOException("Unable to read generated images"); }
				for (File image : images) {
					byte[] rgba = Files.readAllBytes(image.toPath());
					if (rgba.length != 512 * 256 * 4) { throw new IOException("Invalid readback size"); }
					int[] pixels = new int[512 * 256];
					for (int i = 0; i < pixels.length; ++i) {
						pixels[i] = 0xFF000000 | (rgba[i * 4] & 255) << 16 | (rgba[i * 4 + 1] & 255) << 8 | (rgba[i * 4 + 2] & 255);
					}
					Bitmap bitmap = Bitmap.createBitmap(pixels, 512, 256, Bitmap.Config.ARGB_8888);
					try (OutputStream out = new FileOutputStream(new File(directory(), image.getName().replace(".rgba", ".png")))) {
						if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) { throw new IOException("PNG export failed"); }
					} finally { bitmap.recycle(); }
					Files.delete(image.toPath());
				}
				return result;
			});
		}

		void export(Uri uri) {
			work("Exporting test results…", () -> {
				try (OutputStream stream = getApplication().getContentResolver().openOutputStream(uri, "wt")) {
					if (stream == null) { throw new IOException("Unable to open export document"); }
					try (ZipOutputStream zip = new ZipOutputStream(stream)) {
						File[] files = directory().listFiles();
						if (files == null) { throw new IOException("No test results"); }
						for (File file : files) {
							zip.putNextEntry(new ZipEntry(file.getName()));
							Files.copy(file.toPath(), zip);
							zip.closeEntry();
						}
					}
				}
				return "Report and images exported.\n" + new String(Files.readAllBytes(report().toPath()), java.nio.charset.StandardCharsets.UTF_8);
			});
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
