#include "image-dl.h"
#include <curl/curl.h>
#include <cjson/cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BROWSER_UA \
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 " \
    "(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36"

struct MemBuf { char *data; size_t len; };

static size_t write_cb(void *ptr, size_t size, size_t nmemb, void *ud) {
    size_t total = size * nmemb;
    struct MemBuf *m = ud;
    m->data = realloc(m->data, m->len + total + 1);
    memcpy(m->data + m->len, ptr, total);
    m->len += total;
    m->data[m->len] = 0;
    return total;
}

static size_t write_file_cb(void *ptr, size_t size, size_t nmemb, FILE *stream) {
    return fwrite(ptr, size, nmemb, stream);
}

static char *get_downloads_dir(void) {
    const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (dir && *dir) return g_strdup(dir);
    const char *home = g_get_home_dir();
    return g_build_filename(home, "Downloads", NULL);
}

void image_list_free(ImageItem **list, int count) {
    if (!list) return;
    for (int i = 0; i < count; i++) {
        if (list[i]) {
            free(list[i]->title);
            free(list[i]->url);
            free(list[i]->thumbnail_url);
            free(list[i]->creator);
            free(list[i]->license);
            free(list[i]);
        }
    }
    free(list);
}

ImageItem **search_images(const char *query, int *count) {
    *count = 0;
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;

    char *encoded = curl_easy_escape(curl, query, 0);
    if (!encoded) { curl_easy_cleanup(curl); return NULL; }

    char url[1024];
    snprintf(url, sizeof(url),
             "https://api.openverse.org/v1/images/?q=%s&page_size=20",
             encoded);
    curl_free(encoded);

    struct MemBuf m = { malloc(1), 0 };
    m.data[0] = 0;

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, BROWSER_UA);

    CURLcode res = curl_easy_perform(curl);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        fprintf(stderr, "Error de red: %s\n", curl_easy_strerror(res));
        free(m.data);
        return NULL;
    }

    cJSON *root = cJSON_Parse(m.data);
    free(m.data);
    if (!root) {
        fprintf(stderr, "Error al parsear JSON de Openverse\n");
        return NULL;
    }

    cJSON *results = cJSON_GetObjectItem(root, "results");
    if (!results || !cJSON_IsArray(results)) {
        cJSON_Delete(root);
        return NULL;
    }

    int n = cJSON_GetArraySize(results);
    ImageItem **list = calloc(n, sizeof(ImageItem *));

    for (int i = 0; i < n; i++) {
        cJSON *item = cJSON_GetArrayItem(results, i);
        cJSON *title   = cJSON_GetObjectItem(item, "title");
        cJSON *url_obj = cJSON_GetObjectItem(item, "url");
        cJSON *creator = cJSON_GetObjectItem(item, "creator");
        cJSON *license = cJSON_GetObjectItem(item, "license");

        if (url_obj && cJSON_IsString(url_obj) && url_obj->valuestring) {
            ImageItem *img = malloc(sizeof(ImageItem));
            img->title = strdup((title && cJSON_IsString(title)) ? title->valuestring : "Sin título");
            img->url   = strdup(url_obj->valuestring);
            img->thumbnail_url = strdup(img->url);
            img->creator = strdup((creator && cJSON_IsString(creator)) ? creator->valuestring : "Desconocido");
            img->license = strdup((license && cJSON_IsString(license)) ? license->valuestring : "?");
            list[*count] = img;
            (*count)++;
        }
    }

    cJSON_Delete(root);
    if (*count == 0) { free(list); return NULL; }
    return list;
}

int download_image(const char *url, const char *filepath) {
    CURL *curl = curl_easy_init();
    if (!curl) return -1;

    FILE *fp = fopen(filepath, "wb");
    if (!fp) { curl_easy_cleanup(curl); return -1; }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_file_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, fp);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, BROWSER_UA);

    CURLcode res = curl_easy_perform(curl);
    fclose(fp);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) { unlink(filepath); return -1; }
    return 0;
}

static GdkPixbuf *try_load_pixbuf(const char *url, int w, int h, long *http_code) {
    CURL *curl = curl_easy_init();
    if (!curl) return NULL;

    struct MemBuf m = { malloc(1), 0 };
    m.data[0] = 0;

    struct curl_slist *headers = NULL;
    headers = curl_slist_append(headers, "Accept: image/*");

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &m);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 5L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, BROWSER_UA);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);

    CURLcode res = curl_easy_perform(curl);
    *http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, http_code);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK || m.len == 0) {
        fprintf(stderr, "[pixbuf] curl falló o vacío (HTTP %ld): %s\n", *http_code, url);
        free(m.data);
        return NULL;
    }

    GdkPixbufLoader *loader = gdk_pixbuf_loader_new();
    GError *err = NULL;
    gboolean ok = gdk_pixbuf_loader_write(loader, (const guchar *)m.data, m.len, &err);
    if (err) { fprintf(stderr, "[pixbuf] loader_write: %s\n", err->message); g_error_free(err); err = NULL; }
    if (ok) gdk_pixbuf_loader_close(loader, &err);
    if (err) { fprintf(stderr, "[pixbuf] loader_close: %s\n", err->message); g_error_free(err); err = NULL; }

    GdkPixbuf *pix = gdk_pixbuf_loader_get_pixbuf(loader);
    GdkPixbuf *scaled = NULL;
    if (pix)
        scaled = gdk_pixbuf_scale_simple(pix, w, h, GDK_INTERP_BILINEAR);

    g_object_unref(loader);
    free(m.data);
    return scaled;
}

GdkPixbuf *load_thumbnail_pixbuf(const char *url, int w, int h) {
    if (!url || !*url) return NULL;
    long code = 0;
    GdkPixbuf *pix = try_load_pixbuf(url, w, h, &code);
    if (!pix) fprintf(stderr, "[thumb] No se pudo cargar (HTTP %ld): %s\n", code, url);
    return pix;
}

void open_image_viewer(const char *filepath) {
    const char *cmds[] = { "xdg-open", "open", NULL };
    for (int i = 0; cmds[i]; i++) {
        gchar *path = g_find_program_in_path(cmds[i]);
        if (path) {
            g_free(path);
            gchar *argv[] = { (gchar *)cmds[i], (gchar *)filepath, NULL };
            g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
            return;
        }
    }
    fprintf(stderr, "No se encontró visor de imágenes.\n");
}

/* ============================================================
 *  UI GTK con preview forzado (sin filter_func)
 * ============================================================ */
typedef struct {
    GtkWidget *window;
    GtkWidget *entry;
    GtkWidget *list_box;
    GtkWidget *status_label;
    ImageItem **results;
    int count;
} AppWidgets;

static AppWidgets g_app;

typedef struct {
    int index;
    char *url;
    GtkWidget *image_widget;
} ThumbJob;

typedef struct {
    GtkWidget *image_widget;
    GdkPixbuf *pixbuf;
} ThumbResult;

static gboolean apply_thumb_idle(gpointer data) {
    ThumbResult *r = data;
    fprintf(stderr, "[thumb] apply: widget=%p pixbuf=%p\n",
            (void*)r->image_widget, (void*)r->pixbuf);

    if (GTK_IS_IMAGE(r->image_widget)) {
        if (r->pixbuf) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(r->image_widget), r->pixbuf);
            gtk_widget_queue_draw(r->image_widget);
            g_object_unref(r->pixbuf);
        } else {
            gtk_image_set_from_icon_name(GTK_IMAGE(r->image_widget),
                                          "image-missing",
                                          GTK_ICON_SIZE_DIALOG);
            gtk_widget_queue_draw(r->image_widget);
        }
    }
    g_free(r);
    return G_SOURCE_REMOVE;
}

static gpointer thumb_thread(gpointer data) {
    ThumbJob *job = data;
    fprintf(stderr, "[thumb] Hilo idx=%d url=%s\n", job->index, job->url);

    GdkPixbuf *pix = load_thumbnail_pixbuf(job->url, 160, 90);

    ThumbResult *r = g_new0(ThumbResult, 1);
    r->image_widget = job->image_widget;
    r->pixbuf = pix;
    g_idle_add(apply_thumb_idle, r);

    g_free(job->url);
    g_free(job);
    return NULL;
}

/* Lanza la carga de la miniatura para una fila concreta */
static void start_thumb_for_row(GtkWidget *img, int idx) {
    if (!img || idx < 0 || idx >= g_app.count || !g_app.results[idx]) return;

    ThumbJob *job = g_new0(ThumbJob, 1);
    job->index        = idx;
    job->url          = g_strdup(g_app.results[idx]->thumbnail_url);
    job->image_widget = img;

    GThread *t = g_thread_new("thumb", thumb_thread, job);
    g_thread_unref(t);
}

static void clear_results(void) {
    if (g_app.results) {
        image_list_free(g_app.results, g_app.count);
        g_app.results = NULL;
        g_app.count = 0;
    }
    GList *children = gtk_container_get_children(GTK_CONTAINER(g_app.list_box));
    for (GList *l = children; l; l = l->next)
        gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(children);
}

static void on_download_clicked(GtkButton *btn, gpointer user_data) {
    int idx = GPOINTER_TO_INT(user_data);
    if (idx < 0 || idx >= g_app.count || !g_app.results[idx]) return;

    ImageItem *img = g_app.results[idx];
    char *downloads = get_downloads_dir();
    if (!downloads) {
        gtk_label_set_text(GTK_LABEL(g_app.status_label),
                           "No se pudo encontrar la carpeta de Descargas.");
        return;
    }

    char *filename = g_strdup_printf("imagen_%d.jpg", idx);
    char *filepath = g_build_filename(downloads, filename, NULL);
    g_free(filename);
    g_free(downloads);

    gtk_label_set_text(GTK_LABEL(g_app.status_label), "Descargando...");
    while (gtk_events_pending()) gtk_main_iteration();

    if (download_image(img->url, filepath) == 0) {
        gchar *msg = g_strdup_printf("Descargado: %s", filepath);
        gtk_label_set_text(GTK_LABEL(g_app.status_label), msg);
        g_free(msg);
        open_image_viewer(filepath);
    } else {
        gtk_label_set_text(GTK_LABEL(g_app.status_label), "Error al descargar.");
    }
    g_free(filepath);
}

static void on_search_clicked(GtkWidget *widget, gpointer data) {
    const char *query = gtk_entry_get_text(GTK_ENTRY(g_app.entry));
    if (!query || !*query) return;

    clear_results();
    gtk_label_set_text(GTK_LABEL(g_app.status_label), "Buscando...");
    while (gtk_events_pending()) gtk_main_iteration();

    int n = 0;
    ImageItem **results = search_images(query, &n);

    if (!results || n == 0) {
        gtk_label_set_text(GTK_LABEL(g_app.status_label), "Sin resultados.");
        return;
    }

    g_app.results = results;
    g_app.count = n;

    /* Guardamos los GtkImage en un array para lanzar las descargas después */
    GtkWidget **images = g_new0(GtkWidget *, n);

    for (int i = 0; i < n; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_container_set_border_width(GTK_CONTAINER(row), 4);

        GtkWidget *img = gtk_image_new_from_icon_name("image-x-generic",
                                                      GTK_ICON_SIZE_DIALOG);
        gtk_widget_set_size_request(img, 160, 90);
        gtk_widget_show(img);
        gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
        images[i] = img;

        char markup[1024];
        gchar *title_esc   = g_markup_escape_text(results[i]->title, -1);
        gchar *creator_esc = g_markup_escape_text(results[i]->creator, -1);
        snprintf(markup, sizeof(markup), "<b>%s</b>\n<small>%s (%s)</small>",
                 title_esc, creator_esc, results[i]->license);
        g_free(title_esc);
        g_free(creator_esc);

        GtkWidget *label = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(label), markup);
        gtk_label_set_xalign(GTK_LABEL(label), 0);
        gtk_label_set_ellipsize(GTK_LABEL(label), PANGO_ELLIPSIZE_END);
        gtk_box_pack_start(GTK_BOX(row), label, TRUE, TRUE, 0);

        GtkWidget *btn = gtk_button_new_with_label("Descargar");
        g_signal_connect(btn, "clicked", G_CALLBACK(on_download_clicked), GINT_TO_POINTER(i));
        gtk_box_pack_start(GTK_BOX(row), btn, FALSE, FALSE, 0);

        gtk_widget_show_all(row);
        gtk_list_box_insert(GTK_LIST_BOX(g_app.list_box), row, -1);
    }

    /* Forzar el layout antes de lanzar las descargas */
    while (gtk_events_pending()) gtk_main_iteration();

    /* Lanzar la carga de las miniaturas de todas las filas */
    for (int i = 0; i < n; i++) {
        start_thumb_for_row(images[i], i);
    }
    g_free(images);

    gchar *msg = g_strdup_printf("%d resultados encontrados.", n);
    gtk_label_set_text(GTK_LABEL(g_app.status_label), msg);
    g_free(msg);
}

static void activate(GtkApplication *app, gpointer user_data) {
    g_app.window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(g_app.window), "Buscador y Descargador de Imágenes");
    gtk_window_set_default_size(GTK_WINDOW(g_app.window), 800, 600);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 8);
    gtk_container_add(GTK_CONTAINER(g_app.window), vbox);

    GtkWidget *hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_pack_start(GTK_BOX(vbox), hbox, FALSE, FALSE, 0);

    g_app.entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(g_app.entry), "Buscar imágenes...");
    g_signal_connect(g_app.entry, "activate", G_CALLBACK(on_search_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), g_app.entry, TRUE, TRUE, 0);

    GtkWidget *btn = gtk_button_new_with_label("Buscar");
    g_signal_connect(btn, "clicked", G_CALLBACK(on_search_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(hbox), btn, FALSE, FALSE, 0);

    g_app.status_label = gtk_label_new("Listo.");
    gtk_label_set_xalign(GTK_LABEL(g_app.status_label), 0);
    gtk_box_pack_start(GTK_BOX(vbox), g_app.status_label, FALSE, FALSE, 0);

    GtkWidget *scrolled = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(vbox), scrolled, TRUE, TRUE, 0);

    g_app.list_box = gtk_list_box_new();
    gtk_container_add(GTK_CONTAINER(scrolled), g_app.list_box);

    gtk_widget_show_all(g_app.window);
}

int main(int argc, char **argv) {
    curl_global_init(CURL_GLOBAL_DEFAULT);

    GtkApplication *app = gtk_application_new("org.example.imagedl",
                                              G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);

    clear_results();
    g_object_unref(app);
    curl_global_cleanup();
    return status;
}