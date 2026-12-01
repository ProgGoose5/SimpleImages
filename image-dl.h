#ifndef IMAGE_DL_H
#define IMAGE_DL_H

#include <gtk/gtk.h>
#include <glib.h>

typedef struct {
    char *title;
    char *url;            /* URL directa a la imagen completa */
    char *thumbnail_url;  /* URL de miniatura; si falla, se usa url como fallback */
    char *creator;
    char *license;
} ImageItem;

void image_list_free(ImageItem **list, int count);

ImageItem **search_images(const char *query, int *count);

int download_image(const char *url, const char *filepath);

/* Descarga una imagen a memoria y la devuelve como GdkPixbuf escalado.
   El pixbuf original se libera; el llamador es dueño del resultado. */
GdkPixbuf *load_thumbnail_pixbuf(const char *url, int w, int h);

void open_image_viewer(const char *filepath);

#endif