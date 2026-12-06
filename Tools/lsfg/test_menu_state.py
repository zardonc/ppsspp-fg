# Copyright (c) 2012- PPSSPP Project.
# SPDX-License-Identifier: GPL-3.0-or-later
#
# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, version 3.0 or later versions.
# This program is distributed without any warranty; see the GNU General
# Public License for details.

"""Exercise the production import/check worker on the JVM with Android/JNI test doubles.

Native PE/shader validation is covered separately by test_dll.cpp.
"""
import argparse
from pathlib import Path
import subprocess
import tempfile

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--java-home', type=Path, required=True)
args = parser.parse_args()
root = Path(__file__).resolve().parents[2]
source = (root / 'android/src/org/ppsspp/ppsspp/LsfgTestActivity.java').read_text(encoding='utf-8')
model = 'public static class TestModel extends AndroidViewModel {' + source.split(
    'public static class TestModel extends AndroidViewModel {', 1)[1].split('\t\tvoid run(int outputs)', 1)[0]
model += 'private interface Task { String run() throws Exception; } }'

harness = r'''
import java.io.*;
import java.nio.file.*;
import java.nio.charset.StandardCharsets;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicBoolean;

public class MenuStateCheck {
    static class Uri { final File file; Uri(File file) { this.file = file; } }
    static class Application {
        final File dir;
        final BlockingQueue<Runnable> main = new LinkedBlockingQueue<>();
        Application(File dir) { this.dir = dir; }
        File getFilesDir() { return dir; }
        Application getContentResolver() { return this; }
        InputStream openInputStream(Uri uri) throws IOException {
            return uri.file == null ? null : new FileInputStream(uri.file);
        }
        Executor getMainExecutor() { return main::add; }
    }
    static class AndroidViewModel {
        final Application app;
        AndroidViewModel(Application app) { this.app = app; }
        Application getApplication() { return app; }
    }
    static class MutableLiveData<T> {
        volatile T value;
        MutableLiveData(T value) { this.value = value; }
        void setValue(T value) { this.value = value; }
    }
    static String validateDLL(String path) throws IOException {
        if (!java.util.Arrays.equals(Files.readAllBytes(Path.of(path)), new byte[] {1, 2, 3})) {
            throw new IOException("Bad shader fingerprint");
        }
        return "Verified";
    }
    // PRODUCTION_MODEL
    static void finish(TestModel model, String expected) throws Exception {
        check(TestModel.busy.get(), "Worker must remain busy until the main-thread result is applied");
        Runnable completion = model.app.main.poll(5, TimeUnit.SECONDS);
        check(completion != null, "Worker did not finish");
        completion.run();
        check(!TestModel.busy.get(), "Busy flag not cleared");
        check(TestModel.status.value.startsWith(expected), "Unexpected status: " + TestModel.status.value);
        check(!new File(model.app.dir, "Lossless.pending").exists(), "Temporary DLL was retained");
    }
    static void check(boolean condition, String message) {
        if (!condition) { throw new AssertionError(message); }
    }
    public static void main(String[] args) throws Exception {
        TestModel model = new TestModel(new Application(new File(args[0])));
        try {
            model.checkDLL(); finish(model, "Not selected");
            Path good = Path.of(args[0], "good.dll");
            Files.write(good, new byte[] {1, 2, 3});
            model.importDLL(new Uri(good.toFile())); finish(model, "Selected");
            model.checkDLL(); finish(model, "Selected");
            Path bad = Path.of(args[0], "bad.dll");
            Files.write(bad, new byte[] {4});
            model.importDLL(new Uri(bad.toFile())); finish(model, "FAILED: Bad shader fingerprint");
            check(java.util.Arrays.equals(Files.readAllBytes(model.dll().toPath()), new byte[] {1, 2, 3}), "Failed import destroyed previous DLL");
            TestModel.lastImportError = null; // Simulate the next process reading the saved failure.
            model = new TestModel(model.app);
            model.checkDLL(); finish(model, "Invalid DLL: Bad shader fingerprint");
            model.importDLL(new Uri(good.toFile())); finish(model, "Selected");
            check(!model.importError().exists(), "Successful import retained blocking error");
            model.importDLL(new Uri(null)); finish(model, "FAILED: Unable to open selected document");
            model.checkDLL(); finish(model, "Invalid DLL:");
            model.importDLL(new Uri(good.toFile())); finish(model, "Selected");
            Path large = Path.of(args[0], "large.dll");
            try (RandomAccessFile file = new RandomAccessFile(large.toFile(), "rw")) { file.setLength(32L * 1024 * 1024 + 1); }
            model.importDLL(new Uri(large.toFile()));
            model.checkDLL(); // Cannot race a second validation against an import.
            finish(model, "FAILED: DLL exceeds 32 MiB");
            check(model.app.main.isEmpty(), "Concurrent check bypassed the busy gate");
            model.importDLL(new Uri(good.toFile())); finish(model, "Selected");
            Files.write(model.dll().toPath(), new byte[] {9});
            model.checkDLL(); finish(model, "FAILED: Bad shader fingerprint");
            Files.delete(model.dll().toPath());
            model.checkDLL(); finish(model, "Not selected");
            Files.createDirectory(model.importError().toPath());
            model.checkDLL(); finish(model, "FAILED:");
            model.importDLL(new Uri(bad.toFile())); finish(model, "FAILED:");
            Files.delete(model.importError().toPath());
            model.checkDLL(); finish(model, "Invalid DLL: Bad shader fingerprint");
            model.importDLL(new Uri(good.toFile())); finish(model, "Selected");
            System.out.println("Menu DLL state self-check passed: missing, validated, rejected, preserved, retry, unreadable, oversize, busy, modified and deleted");
        } finally { TestModel.worker.shutdownNow(); }
    }
}
'''.replace('// PRODUCTION_MODEL', model)

with tempfile.TemporaryDirectory(prefix='lsfg-menu-') as directory:
    folder = Path(directory)
    java_source = folder / 'MenuStateCheck.java'
    java_source.write_text(harness, encoding='utf-8')
    suffix = '.exe' if (args.java_home / 'bin/java.exe').exists() else ''
    subprocess.run([str(args.java_home / f'bin/javac{suffix}'), '-encoding', 'UTF-8', str(java_source)], check=True)
    subprocess.run([str(args.java_home / f'bin/java{suffix}'), '-cp', directory, 'MenuStateCheck', directory], check=True)
