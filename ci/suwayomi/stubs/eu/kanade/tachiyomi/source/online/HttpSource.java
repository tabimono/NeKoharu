package eu.kanade.tachiyomi.source.online;

import eu.kanade.tachiyomi.source.model.FilterList;
import eu.kanade.tachiyomi.source.model.MangasPage;
import kotlin.coroutines.Continuation;

public abstract class HttpSource {
    public long getId() { return 0; }
    public abstract String getName();
    public abstract String getLang();
    public abstract boolean getSupportsLatest();
    public abstract String getBaseUrl();
    public Object getPopularManga(int page, Continuation<? super MangasPage> then) { return null; }
    public Object getLatestUpdates(int page, Continuation<? super MangasPage> then) { return null; }
    public Object getSearchManga(int page, String query, FilterList filters, Continuation<? super MangasPage> then) { return null; }
}
