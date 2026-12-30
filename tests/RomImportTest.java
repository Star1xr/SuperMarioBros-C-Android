package com.supermariobros.c;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

public final class RomImportTest {
    interface Checked { void run() throws IOException; }
    static void rejected(Checked action) throws IOException {
        try { action.run(); throw new AssertionError("Invalid document accepted"); }
        catch (IOException expected) { /* expected */ }
    }
    public static void main(String[] args) throws IOException {
        byte[] synthetic = new byte[RomImport.SIZE];
        synthetic[0]='N';synthetic[1]='E';synthetic[2]='S';synthetic[3]=0x1a;synthetic[4]=2;synthetic[5]=1;
        if (!RomImport.validHeader(synthetic)) throw new AssertionError("Synthetic iNES header rejected");
        rejected(() -> RomImport.validate(synthetic)); // valid header, wrong payload
        synthetic[6]=4; // trainer
        if (RomImport.validHeader(synthetic)) throw new AssertionError("Trainer accepted");
        synthetic[6]=0;
        rejected(() -> RomImport.readBounded(new ByteArrayInputStream(Arrays.copyOf(synthetic, synthetic.length-1))));
        rejected(() -> RomImport.readBounded(new ByteArrayInputStream(Arrays.copyOf(synthetic, synthetic.length+1))));
        if (RomImport.readBounded(new ByteArrayInputStream(synthetic)).length != RomImport.SIZE) throw new AssertionError();
        Path dir=Files.createTempDirectory("smb-import-test");
        Path old=Files.write(dir.resolve("prior.nes"),new byte[]{1,2,3});
        rejected(() -> RomImport.copy(new ByteArrayInputStream(synthetic),dir.toFile()));
        try (java.util.stream.Stream<Path> files=Files.list(dir)) {
            if(files.count()!=1) throw new AssertionError("Failed import wrote a file");
        }
        if(!Arrays.equals(Files.readAllBytes(old),new byte[]{1,2,3})) throw new AssertionError("Prior file changed");
        Files.delete(old);Files.delete(dir);
        if (!RomImport.safeImportedName("smb-import-123.nes") || RomImport.safeImportedName("../a.nes") || RomImport.safeImportedName("smb-import-../a.nes")) throw new AssertionError("Unsafe filename");
        System.out.println("ROM header, bounded read, wrong-payload rejection, safe name and no-overwrite tests passed");
    }
}
