package com.supermariobros.c;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;

/** The native engine is a port of SMB PRG0, not a general-purpose NES emulator. */
final class RomImport {
    static final int SIZE = 16 + 32768 + 8192;
    // Headerless PRG+CHR SHA-1 published in the catalog for Super Mario Bros. (World), PRG0.
    // The iNES header varies between dumps; the payload must be identical.
    private static final String EXPECTED = "facee9c577a5262dbe33ac4930bb0b58c8c037f7";

    static boolean validHeader(byte[] rom) {
        return rom.length == SIZE && rom[0] == 'N' && rom[1] == 'E'
                && rom[2] == 'S' && rom[3] == 0x1a && rom[4] == 2 && rom[5] == 1
                && (rom[6] & 0xf4) == 0 && (rom[7] & 0xf3) == 0;
    }

    static byte[] readBounded(InputStream input) throws IOException {
        byte[] data = new byte[SIZE];
        int count = 0;
        while (count < data.length) {
            int read = input.read(data, count, data.length - count);
            if (read < 0) throw new IOException("ROM is incomplete.");
            if (read == 0) {
                int next = input.read();
                if (next < 0) throw new IOException("ROM is incomplete.");
                data[count++] = (byte) next;
            } else {
                count += read;
            }
        }
        if (input.read() != -1) throw new IOException("ROM has an unsupported size.");
        return data;
    }

    static void validate(byte[] data) throws IOException {
        if (!validHeader(data)) {
            throw new IOException("Choose an unmodified Super Mario Bros. (World/JU, PRG0) .nes file.");
        }
        try {
            MessageDigest sha = MessageDigest.getInstance("SHA-1");
            sha.update(data, 16, data.length - 16);
            StringBuilder hash = new StringBuilder(40);
            for (byte b : sha.digest()) hash.append(String.format(java.util.Locale.ROOT, "%02x", b & 0xff));
            if (!EXPECTED.equals(hash.toString())) {
                throw new IOException("This ROM is not the supported Super Mario Bros. PRG0 version.");
            }
        } catch (NoSuchAlgorithmException e) {
            throw new IOException("ROM verification is unavailable.", e);
        }
    }

    /**
     * Validate before writing. Use private generated filenames, not a document provider's filename.
     * File.createTempFile atomically reserves a unique name; no existing ROM is overwritten.
     */
    static File copy(InputStream input, File directory) throws IOException {
        byte[] data = readBounded(input);
        validate(data);
        File root = directory.getCanonicalFile();
        if (!root.isDirectory() && !root.mkdirs() && !root.isDirectory()) {
            throw new IOException("ROM storage is unavailable.");
        }
        File target = File.createTempFile("smb-import-", ".nes", root);
        boolean success = false;
        try {
            try (FileOutputStream output = new FileOutputStream(target)) {
                output.write(data);
                output.getFD().sync();
            }
            success = true;
        } finally {
            if (!success) target.delete();
        }
        return target;
    }

    static boolean safeImportedName(String name) {
        return name != null && name.matches("smb-import-[A-Za-z0-9-]+\\.nes");
    }
}
