// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <gtk/gtk.h>

typedef struct {
  GtkWidget *window;
  GtkWidget *da;
  GtkWidget *status_label;

  char **filenames;
  int num_files;
  int current_idx;

  // GdkTexture *current_texture;
  GdkPixbuf *current_pixbuf;

  double zoom;
  double pan_x, pan_y;
  int rotation; // 0, 90, 180, 270

  gboolean fit_to_screen;
  gboolean awaiting_rotate;
  gboolean is_fullscreen;
  gboolean show_statusbar;
} AppState;


