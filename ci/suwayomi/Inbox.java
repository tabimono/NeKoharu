package io.github.tabimono.tsurugi;

import eu.kanade.tachiyomi.source.model.FilterList;
import eu.kanade.tachiyomi.source.model.MangasPage;
import eu.kanade.tachiyomi.source.online.HttpSource;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.Base64;
import java.util.List;
import kotlin.coroutines.Continuation;
import suwayomi.tachidesk.server.ApplicationDirs;
import uy.kohesive.injekt.InjektKt;

/**
 * Takes the chapters Tsurugi sends into the folder of Suwayomi's own Local source, which has no way in over its API. A search
 * of six lines is a piece of a file: "tsurugi", the manga's folder, the file's name, where in the file the piece goes, how
 * long the file is, and the piece in Base64. Any other search finds nothing.
 */
public class Inbox extends HttpSource {
    @Override public long getId() { return 7391845520911L; }
    @Override public String getName() { return "Tsurugi"; }
    @Override public String getLang() { return "all"; }
    @Override public boolean getSupportsLatest() { return false; }
    @Override public String getBaseUrl() { return "https://github.com/tabimono/Tsurugi"; }

    @Override public Object getPopularManga(int page, Continuation<? super MangasPage> then) { return nothing(); }
    @Override public Object getLatestUpdates(int page, Continuation<? super MangasPage> then) { return nothing(); }
    @Override public Object getSearchManga(int page, String query, FilterList filters, Continuation<? super MangasPage> then) {
        String[] own = query.split("\n", -1);
        if (own.length == 6 && own[0].equals("tsurugi")) {
            try {
                take(own[1], own[2], Long.parseLong(own[3]), Long.parseLong(own[4]), Base64.getDecoder().decode(own[5]));
            } catch (IOException e) {
                throw new IllegalStateException("the Local source's folder can't be written: " + e, e);
            }
        }
        return nothing();
    }
    private static MangasPage nothing() { return new MangasPage(List.of(), false); }

    /** The file takes its place once it's whole, so nobody reads a part of it. */
    private static synchronized void take(String folder, String file, long from, long size, byte[] piece) throws IOException {
        if (!plain(folder) || !plain(file)) throw new IllegalArgumentException("not a file's name");
        ApplicationDirs dirs = InjektKt.getInjekt().getInstance(ApplicationDirs.class);
        Path manga = Paths.get(dirs.getLocalMangaRoot()).resolve(folder);
        Files.createDirectories(manga);
        Path part = manga.resolve("." + file + ".part");
        if (from == 0) Files.write(part, piece);
        else {
            if (!Files.exists(part) || Files.size(part) != from) throw new IllegalStateException("a piece of the file is missing");
            Files.write(part, piece, StandardOpenOption.APPEND);
        }
        if (from + piece.length == size) Files.move(part, manga.resolve(file), StandardCopyOption.REPLACE_EXISTING);
    }
    private static boolean plain(String name) {
        return !name.isEmpty() && !name.startsWith(".") && name.indexOf('/') < 0 && name.indexOf('\\') < 0 && name.indexOf('\0') < 0;
    }
}
