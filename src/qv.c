
#include "config.h"

#include <errno.h>
#include <getopt.h>
#include <stdlib.h>
#include <string.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <libexif/exif-data.h>

#include "basics.h"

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

static inline void
g_freep(void *p)
{
  g_free(*(void**) p);
  *(void**)p = NULL;
}

static inline void
g_error_freep(GError **error)
{
  if (!*error)
    return;

  g_error_free(*error);
  *error = NULL;
}

static void
on_draw(GtkDrawingArea *area _unused_, cairo_t *cr,
	int width, int height, gpointer data)
{
  AppState *app = (AppState *)data;
  if (!app->current_pixbuf)
    return;

  int tex_w = gdk_pixbuf_get_width(app->current_pixbuf);
  int tex_h = gdk_pixbuf_get_height(app->current_pixbuf);

  // Set background to black
  cairo_set_source_rgb(cr, 0, 0, 0);
  cairo_paint(cr);

  cairo_translate(cr, width / 2.0 + app->pan_x, height / 2.0 + app->pan_y);
  cairo_rotate(cr, app->rotation * G_PI / 180.0);

  double scale = app->zoom;
  if (app->fit_to_screen)
    {
      double w_scale = (double)width / tex_w;
      double h_scale = (double)height / tex_h;
      if (app->rotation == 90 || app->rotation == 270)
	{
	  w_scale = (double)width / tex_h;
	  h_scale = (double)height / tex_w;
        }
      scale = w_scale < h_scale ? w_scale : h_scale;
    }

  cairo_scale(cr, scale, scale);
  gdk_cairo_set_source_pixbuf(cr, app->current_pixbuf, -tex_w / 2.0, -tex_h / 2.0);
  cairo_paint(cr);
}

static void
update_status_bar(AppState *app)
{
  _cleanup_(g_freep) char *title = NULL;
  const char *file = app->filenames[app->current_idx];
  const char *basename = g_strrstr(file, "/");
  basename = basename ? basename + 1 : file;


  title = g_strdup_printf("qv - %s (%d/%d)", basename,
			  app->current_idx + 1, app->num_files);
  gtk_window_set_title(GTK_WINDOW(app->window), title);

  if (!app->current_pixbuf)
    return;

  int tex_w = gdk_pixbuf_get_width(app->current_pixbuf);
  int tex_h = gdk_pixbuf_get_height(app->current_pixbuf);

  double display_zoom = app->zoom;
  if (app->fit_to_screen)
    {
      int width = gtk_widget_get_width(app->da);
      int height = gtk_widget_get_height(app->da);
      if (width > 0 && height > 0)
	{
	  double w_scale = (double)width / tex_w;
	  double h_scale = (double)height / tex_h;
	  if (app->rotation == 90 || app->rotation == 270)
	    {
	      w_scale = (double)width / tex_h;
	      h_scale = (double)height / tex_w;
            }
	  display_zoom = w_scale < h_scale ? w_scale : h_scale;
        }
    }

  _cleanup_(g_freep) char *markup =
    g_strdup_printf("<span background='black' foreground='white'>"
		    "  [%d/%d] %s  |  %d x %d  |  Zoom: %.0f%%  "
		    "</span>",
		    app->current_idx + 1, app->num_files, basename,
		    tex_w, tex_h, display_zoom * 100.0);

  gtk_label_set_markup(GTK_LABEL(app->status_label), markup);
}

static void
show_error_dialog(AppState *app, const char *detail)
{
  GtkAlertDialog *dialog = gtk_alert_dialog_new("Error");
  gtk_alert_dialog_set_detail(dialog, detail);
  gtk_alert_dialog_show(dialog, GTK_WINDOW(app->window));
  g_object_unref(dialog);
}

static void
load_current_image(AppState *app)
{
  if (app->num_files == 0)
    return;

  g_clear_object(&app->current_pixbuf);

  _cleanup_(g_error_freep) GError *error = NULL;
  app->current_pixbuf = gdk_pixbuf_new_from_file(app->filenames[app->current_idx], &error);

  if (error)
    {
      _cleanup_(g_freep) char *message =
	g_strdup_printf("Error loading image %s: %s", app->filenames[app->current_idx], error->message);
      show_error_dialog(app, message);
      return; // XXX
    }

  app->fit_to_screen = TRUE;
  app->zoom = 1.0;
  app->pan_x = 0;
  app->pan_y = 0;
  app->rotation = 0;
  app->awaiting_rotate = FALSE;

  update_status_bar(app);
  gtk_widget_queue_draw(app->da);
}

static void
show_help_dialog(AppState *app)
{
  GtkAlertDialog *dialog = gtk_alert_dialog_new("Key Bindings");
  gtk_alert_dialog_set_detail(dialog,
			      "PgDn / Space      - Next Picture\n"
			      "PgUp / Backspace  - Previous Picture\n"
			      "q / ESC           - Quit\n"
			      "? / F1            - Show help text\n"
			      "=                 - Adjust image to window (Fit)\n"
			      "1                 - Zoom 100% (Original Size)\n"
			      "+                 - Zoom in by 10%\n"
			      "-                 - Zoom out by 10%\n"
			      "c                 - Center image\n"
			      "d / DEL           - Delete picture from disk\n"
			      "e                 - Display EXIF data\n"
			      "f                 - Toggle Fullscreen\n"
			      "g                 - Open image with GIMP\n"
			      "i                 - Toggle Statusbar\n"
			      "r + a|9|1|2       - Rotate (Auto, 90°, 180°, 270°)\n"
			      "Arrow Keys        - Pan/Move Image");
  gtk_alert_dialog_show(dialog, GTK_WINDOW(app->window));
  g_object_unref(dialog);
}

static void
on_delete_response(GObject *source_object, GAsyncResult *res, gpointer data)
{
  AppState *app = (AppState *)data;
  GtkAlertDialog *dialog = GTK_ALERT_DIALOG(source_object);
  _cleanup_(g_error_freep) GError *error = NULL;

  int response = gtk_alert_dialog_choose_finish(dialog, res, &error);
  if (error)
    return; // XXX

  if (response == 1)
    { // 1 is the destructive "Delete" button
      if (g_unlink(app->filenames[app->current_idx]) != 0)
	{
	  _cleanup_(g_freep) char *message =
	    g_strdup_printf("Error deleting image %s: %s", app->filenames[app->current_idx], g_strerror(errno));
	  show_error_dialog(app, message);
	  return;
	}

      g_free(app->filenames[app->current_idx]);
      for (int i = app->current_idx; i < app->num_files - 1; i++)
	app->filenames[i] = app->filenames[i+1];
      app->num_files--;

      if (app->num_files == 0)
	g_application_quit(g_application_get_default());
      else
	{
	  if (app->current_idx >= app->num_files)
	    app->current_idx = app->num_files - 1;
	  load_current_image(app);
	}
    }
}

static void
show_delete_dialog(AppState *app)
{
  GtkAlertDialog *dialog = gtk_alert_dialog_new("Delete Image?");
  _cleanup_(g_freep) char *detail = NULL;

  detail = g_strdup_printf("Are you sure you want to permanently delete '%s'?", app->filenames[app->current_idx]);
  gtk_alert_dialog_set_detail(dialog, detail);

  const char *buttons[] = {"Cancel", "Delete", NULL};
  gtk_alert_dialog_set_buttons(dialog, buttons);
  gtk_alert_dialog_set_cancel_button(dialog, 0);
  // XXX gtk_alert_dialog_set_destructive_button(dialog, 1);

  gtk_alert_dialog_choose(dialog, GTK_WINDOW(app->window), NULL, on_delete_response, app);
  g_object_unref(dialog);
}

static void
show_exif_dialog(AppState *app)
{
  ExifData *ed = exif_data_new_from_file(app->filenames[app->current_idx]);
  GString *exif_str = g_string_new("");

  if (!ed)
    g_string_append(exif_str, "No EXIF data found in this image.");
  else
    {
      ExifEntry *entries[] = {
	exif_data_get_entry(ed, EXIF_TAG_MAKE),
	exif_data_get_entry(ed, EXIF_TAG_MODEL),
	exif_data_get_entry(ed, EXIF_TAG_DATE_TIME_ORIGINAL),
	exif_data_get_entry(ed, EXIF_TAG_EXPOSURE_TIME),
	exif_data_get_entry(ed, EXIF_TAG_FNUMBER),
	exif_data_get_entry(ed, EXIF_TAG_EXPOSURE_PROGRAM),
	exif_data_get_entry(ed, EXIF_TAG_ISO_SPEED_RATINGS),
	exif_data_get_entry(ed, EXIF_TAG_EXPOSURE_BIAS_VALUE),
	exif_data_get_entry(ed, EXIF_TAG_METERING_MODE),
	exif_data_get_entry(ed, EXIF_TAG_FLASH),
	exif_data_get_entry(ed, EXIF_TAG_FOCAL_LENGTH),
	exif_data_get_entry(ed, EXIF_TAG_WHITE_BALANCE),
	exif_data_get_entry(ed, EXIF_TAG_LENS_MODEL),
	exif_data_get_entry(ed, EXIF_TAG_SOFTWARE),
	exif_data_get_entry(ed, EXIF_TAG_ARTIST),
	NULL // GPS Position - handled separately
      };
      const char *labels[] = {
	"Make", "Model", "Date/Time", "Exposure Time", "F-Number",
	"Exposure Program", "ISO", "Exposure Bias", "Metering Mode",
	"Flash", "Focal Length", "White Balance",
	"Lens", "Firmware Version", "Owner", "GPS Position"
      };

      for (int i = 0; i < 16; i++)
	{
	  if (i == 15)
	    {
	      // Handle GPS Position separately - format as DDM (Degrees, Decimal Minutes)
	      ExifContent *gps_ifd = ed->ifd[EXIF_IFD_GPS];
	      if (gps_ifd)
		{
		  ExifEntry *lat = exif_content_get_entry(gps_ifd, EXIF_TAG_GPS_LATITUDE);
		  ExifEntry *lat_ref = exif_content_get_entry(gps_ifd, EXIF_TAG_GPS_LATITUDE_REF);
		  ExifEntry *lon = exif_content_get_entry(gps_ifd, EXIF_TAG_GPS_LONGITUDE);
		  ExifEntry *lon_ref = exif_content_get_entry(gps_ifd, EXIF_TAG_GPS_LONGITUDE_REF);

		  if (lat && lat_ref && lon && lon_ref && lat->size >= 24 && lon->size >= 24)
		    {
		      ExifByteOrder bo = exif_data_get_byte_order(ed);

		      // Parse latitude (3 rationals: degrees, minutes, seconds)
		      ExifRational lat_deg = exif_get_rational(lat->data, bo);
		      ExifRational lat_min = exif_get_rational(lat->data + 8, bo);
		      ExifRational lat_sec = exif_get_rational(lat->data + 16, bo);

		      // Parse longitude
		      ExifRational lon_deg = exif_get_rational(lon->data, bo);
		      ExifRational lon_min = exif_get_rational(lon->data + 8, bo);
		      ExifRational lon_sec = exif_get_rational(lon->data + 16, bo);

		      // Convert to DDM: decimal_minutes = minutes + (seconds / 60)
		      double lat_dm = (lat_min.denominator ? (double)lat_min.numerator / lat_min.denominator : 0) +
			(lat_sec.denominator ? (double)lat_sec.numerator / lat_sec.denominator / 60.0 : 0);
		      double lon_dm = (lon_min.denominator ? (double)lon_min.numerator / lon_min.denominator : 0) +
			(lon_sec.denominator ? (double)lon_sec.numerator / lon_sec.denominator / 60.0 : 0);

		      unsigned int lat_d = lat_deg.denominator ? lat_deg.numerator / lat_deg.denominator : 0;
		      unsigned int lon_d = lon_deg.denominator ? lon_deg.numerator / lon_deg.denominator : 0;

		      char lat_ref_buf[8], lon_ref_buf[8];
		      exif_entry_get_value(lat_ref, lat_ref_buf, sizeof(lat_ref_buf));
		      exif_entry_get_value(lon_ref, lon_ref_buf, sizeof(lon_ref_buf));

		      g_string_append_printf(exif_str, "%s: %s %u° %.3f %s %u° %.3f\n",
					     labels[i], lat_ref_buf, lat_d, lat_dm, lon_ref_buf, lon_d, lon_dm);
                    }
                }
            }
	  else if (entries[i])
	    {
	      char buf[256];
	      exif_entry_get_value(entries[i], buf, sizeof(buf));
	      if (!isempty(buf))
		g_string_append_printf(exif_str, "%s: %s\n", labels[i], buf);
            }
        }

      if (exif_str->len == 0)
	g_string_append(exif_str, "EXIF data present, but basic tags missing.");
      exif_data_unref(ed);
    }

  GtkAlertDialog *dialog = gtk_alert_dialog_new("EXIF Information");
  gtk_alert_dialog_set_detail(dialog, exif_str->str);
  gtk_alert_dialog_show(dialog, GTK_WINDOW(app->window));
  g_object_unref(dialog);
  g_string_free(exif_str, TRUE);
}

static void
auto_rotate_from_exif(AppState *app)
{
  ExifData *ed = exif_data_new_from_file(app->filenames[app->current_idx]);
  if (ed)
    {
      ExifEntry *entry = exif_data_get_entry(ed, EXIF_TAG_ORIENTATION);
      if (entry)
	{
	  ExifByteOrder bo = exif_data_get_byte_order(ed);
	  int orientation = exif_get_short(entry->data, bo);
	  switch (orientation)
	    {
	    case 3:
	      app->rotation = 180;
	      break;
	    case 6:
	      app->rotation = 90;
	      break;
	    case 8:
	      app->rotation = 270;
	      break;
	    default:
	      app->rotation = 0;
	      break;
            }
        }
      exif_data_unref(ed);
    }
}

// --- Key Event Controller ---
static gboolean
on_key_pressed(GtkEventControllerKey *controller _unused_, guint keyval,
	       guint keycode _unused_, GdkModifierType state _unused_,
	       gpointer user_data)
{
  AppState *app = (AppState *)user_data;
  int r;

  // Handle 2-step rotation state machine
  if (app->awaiting_rotate)
    {
      if (keyval == GDK_KEY_a)
	auto_rotate_from_exif(app);
      else if (keyval == GDK_KEY_9)
	app->rotation = 90;
      else if (keyval == GDK_KEY_1)
	app->rotation = 180;
      else if (keyval == GDK_KEY_2)
	app->rotation = 270;
      app->awaiting_rotate = FALSE;
      gtk_widget_queue_draw(app->da);
      return TRUE;
    }

  switch (keyval)
    {
    case GDK_KEY_Page_Down:  // next image
    case GDK_KEY_space:
      if (app->current_idx + 1 >= app->num_files)
	{
	  gtk_widget_error_bell(app->da);
	  return TRUE;
	}
      app->current_idx++;
      load_current_image(app);
      return TRUE;

    case GDK_KEY_Page_Up:  // previous image
    case GDK_KEY_BackSpace:
      if (app->current_idx == 0)
	{
	  gtk_widget_error_bell(app->da);
	  return TRUE;
	}
      app->current_idx--;
      load_current_image(app);
      return TRUE;

    case GDK_KEY_q:  // quit
    case GDK_KEY_Escape:
      g_application_quit(g_application_get_default());
      return TRUE;

    case GDK_KEY_question: // help text
    case GDK_KEY_F1:
      show_help_dialog(app);
      return TRUE;

    case GDK_KEY_equal:  // adjust image to window
      app->fit_to_screen = TRUE;
      app->pan_x = 0;
      app->pan_y = 0;
      gtk_widget_queue_draw(app->da);
      update_status_bar(app);
      return TRUE;

    case GDK_KEY_1: // show help text
      app->fit_to_screen = FALSE;
      app->zoom = 1.0;
      app->pan_x = 0;
      app->pan_y = 0;
      gtk_widget_queue_draw(app->da);
      update_status_bar(app);
      return TRUE;

    case GDK_KEY_plus:  // zoom in by 10%
    case GDK_KEY_KP_Add:
      {
	if (app->current_pixbuf && app->fit_to_screen)
	  {
	    int width = gtk_widget_get_width(app->da);
	    int height = gtk_widget_get_height(app->da);
	    if (width > 0 && height > 0)
	      {
		int tex_w = gdk_pixbuf_get_width(app->current_pixbuf);
		int tex_h = gdk_pixbuf_get_height(app->current_pixbuf);

		double w_scale = (double)width / tex_w;
		double h_scale = (double)height / tex_h;
		if (app->rotation == 90 || app->rotation == 270)
		  {
		    w_scale = (double)width / tex_h;
		    h_scale = (double)height / tex_w;
		  }
		app->zoom = w_scale < h_scale ? w_scale : h_scale;
	      }
	  }

	app->fit_to_screen = FALSE;
	app->zoom *= 1.1;
	gtk_widget_queue_draw(app->da);
	update_status_bar(app);
	return TRUE;
      }

    case GDK_KEY_minus:  // zoom out by 10%
    case GDK_KEY_KP_Subtract:
      {
	if (!app->current_pixbuf)
	  return TRUE;

	int width = gtk_widget_get_width(app->da);
	int height = gtk_widget_get_height(app->da);
	if (width <= 0 || height <= 0)
	  return TRUE;

	int tex_w = gdk_pixbuf_get_width(app->current_pixbuf);
	int tex_h = gdk_pixbuf_get_height(app->current_pixbuf);

	// Calculate minimum zoom (fit to screen)
	double w_scale = (double)width / tex_w;
	double h_scale = (double)height / tex_h;
	if (app->rotation == 90 || app->rotation == 270)
	  {
	    w_scale = (double)width / tex_h;
	    h_scale = (double)height / tex_w;
	  }
	double min_zoom = w_scale < h_scale ? w_scale : h_scale;

	if (app->fit_to_screen)
	  app->zoom = min_zoom;

	app->fit_to_screen = FALSE;
	app->zoom /= 1.1;

	// Don't allow zoom smaller than window
	if (app->zoom < min_zoom)
	  app->zoom = min_zoom;

	gtk_widget_queue_draw(app->da);
	update_status_bar(app);
	return TRUE;
      }

    case GDK_KEY_c: // center image
      app->pan_x = 0;
      app->pan_y = 0;
      gtk_widget_queue_draw(app->da);
      return TRUE;

    case GDK_KEY_d: // delete image
    case GDK_KEY_Delete:
      show_delete_dialog(app);
      return TRUE;

    case GDK_KEY_e: // show exif data
      show_exif_dialog(app);
      return TRUE;

    case GDK_KEY_f: // toggle fullscreen
      if (app->is_fullscreen)
	gtk_window_unfullscreen(GTK_WINDOW(app->window));
      else
	gtk_window_fullscreen(GTK_WINDOW(app->window));
      app->is_fullscreen = !app->is_fullscreen;
      return TRUE;

    case GDK_KEY_g: // open image in gimp
      {
	_cleanup_(g_freep) char *cmd = g_strdup_printf("gimp \"%s\" &", app->filenames[app->current_idx]);
	r = system(cmd);
	if (r < 0)
	  {
	    _cleanup_(g_freep) char *message =
	      g_strdup_printf("Error starting gimp: %s", g_strerror(errno));
	    show_error_dialog(app, message);
	  }
	return TRUE;
      }

    case GDK_KEY_i:
      gtk_widget_set_visible(app->status_label, !gtk_widget_get_visible(app->status_label));
      return TRUE;

    case GDK_KEY_r:
      app->awaiting_rotate = TRUE;
      return TRUE;

    case GDK_KEY_Up: // move image in window
    case GDK_KEY_Down:
    case GDK_KEY_Left:
    case GDK_KEY_Right:
      {
	if (!app->current_pixbuf)
	  return TRUE;

	int width = gtk_widget_get_width(app->da);
	int height = gtk_widget_get_height(app->da);
	if (width <= 0 || height <= 0) return TRUE;

	int tex_w = gdk_pixbuf_get_width(app->current_pixbuf);
	int tex_h = gdk_pixbuf_get_height(app->current_pixbuf);

	double current_zoom = app->zoom;
	if (app->fit_to_screen)
	  {
	    double w_scale = (double)width / tex_w;
	    double h_scale = (double)height / tex_h;
	    if (app->rotation == 90 || app->rotation == 270)
	      {
		w_scale = (double)width / tex_h;
		h_scale = (double)height / tex_w;
	      }
	    current_zoom = w_scale < h_scale ? w_scale : h_scale;
	  }

	// Check if image is larger than window (needs panning)
	double scaled_w = tex_w * current_zoom;
	double scaled_h = tex_h * current_zoom;
	if (app->rotation == 90 || app->rotation == 270)
	  {
	    double tmp = scaled_w;
	    scaled_w = scaled_h;
	    scaled_h = tmp;
	  }

	// Only allow panning if image is bigger than window
	if (scaled_w <= width && scaled_h <= height)
	  return TRUE;

	// Preserve current zoom when switching from fit_to_screen
	if (app->fit_to_screen)
	  {
	    app->zoom = current_zoom;
	    app->fit_to_screen = FALSE;
	  }

	switch (keyval)
	  {
	  case GDK_KEY_Up:
	    app->pan_y += 50;
	    break;
	  case GDK_KEY_Down:
	    app->pan_y -= 50;
	    break;
	  case GDK_KEY_Left:
	    app->pan_x += 50;
	    break;
	  case GDK_KEY_Right:
	    app->pan_x -= 50;
	    break;
	  }

	gtk_widget_queue_draw(app->da);
	update_status_bar(app);
	return TRUE;
      }
    }
  return FALSE;
}

static void
on_resize(GtkWidget *widget _unused_, int width _unused_,
	  int height _unused_, gpointer data)
{
  AppState *app = (AppState *)data;
  if (app->fit_to_screen)
    update_status_bar(app); // Ensure zoom percentage stays accurate when resizing
}

static void
on_activate(GtkApplication *gtk_app, gpointer user_data)
{
  AppState *app = (AppState *)user_data;

  app->window = gtk_application_window_new(gtk_app);
  gtk_window_set_default_size(GTK_WINDOW(app->window), 800, 600);

  GtkWidget *overlay = gtk_overlay_new();
  gtk_window_set_child(GTK_WINDOW(app->window), overlay);

  app->da = gtk_drawing_area_new();
  gtk_widget_set_vexpand(app->da, TRUE);
  gtk_widget_set_hexpand(app->da, TRUE);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(app->da), on_draw, app, NULL);
  gtk_overlay_set_child(GTK_OVERLAY(overlay), app->da);

  // Keep status updated on manual window resize
  g_signal_connect(app->da, "resize", G_CALLBACK(on_resize), app);

  app->status_label = gtk_label_new("");
  gtk_label_set_use_markup(GTK_LABEL(app->status_label), TRUE);
  gtk_widget_set_halign(app->status_label, GTK_ALIGN_END);
  gtk_widget_set_valign(app->status_label, GTK_ALIGN_END);
  gtk_widget_set_margin_end(app->status_label, 10);
  gtk_widget_set_margin_bottom(app->status_label, 10);
  gtk_widget_set_visible(app->status_label, app->show_statusbar);
  gtk_overlay_add_overlay(GTK_OVERLAY(overlay), app->status_label);

  GtkEventController *key_controller = gtk_event_controller_key_new();
  g_signal_connect(key_controller, "key-pressed", G_CALLBACK(on_key_pressed), app);
  gtk_widget_add_controller(app->window, key_controller);

  load_current_image(app);

  if (app->is_fullscreen)
    gtk_window_fullscreen(GTK_WINDOW(app->window));

  gtk_window_present(GTK_WINDOW(app->window));
}

static void
print_help(void)
{
  fputs("qv - Quick Viewer\n", stdout);
  fputs("Usage: qv [options] files ...\n\n", stdout);

  fputs("  -f, --fullscreen  Start in fullscreen mode\n", stdout);
  fputs("  -i, --statusbar   Display statusbar\n", stdout);
  fputs("  -v, --version     Print program version\n", stdout);
  fputs("  -h  --help        Give this help list\n", stdout);
}

static void
print_error(void)
{
  g_printerr("Try `qv --help' for more information.\n");
}

int
main(int argc, char **argv)
{
  AppState app = {0};

  while (1)
    {
      int c;
      int option_index = 0;
      static struct option long_options[] = {
        {"fullscreen", no_argument, NULL, 'f' },
	{"statusbar",  no_argument, NULL, 'i' },
	{"help",       no_argument, NULL, 'h' },
        {"version",    no_argument, NULL, 'v' },
        {NULL,         0,           NULL, '\0'}
      };

      c = getopt_long (argc, argv, "fihv",
                       long_options, &option_index);
      if (c == (-1))
        break;
      switch (c)
        {
        case 'f':
          app.is_fullscreen = 1;
          break;
	case 'i':
          app.show_statusbar = 1;
          break;
        case 'v':
	  printf("qv (%s) %s\n", PACKAGE, VERSION);
          return 0;
        case 'h':
          print_help();
          return 0;
        default:
          print_error();
          return 1;
        }
    }

  argc -= optind;
  argv += optind;

  if (argc == 0)
    {
      g_printerr("Usage: qv [OPTION]... <image1> [image2] ...\n");
      return EINVAL;
    }

  app.num_files = argc - 1;
  app.filenames = g_malloc_n(app.num_files, sizeof(char*));
  for (int i = 0; i < app.num_files; i++)
    app.filenames[i] = g_strdup(argv[i+1]);

  GtkApplication *gtk_app = gtk_application_new("de.thkukuk.quickviewer", G_APPLICATION_HANDLES_OPEN);
  g_signal_connect(gtk_app, "activate", G_CALLBACK(on_activate), &app);

  int status = g_application_run(G_APPLICATION(gtk_app), 1, argv);

  g_object_unref(gtk_app);
  for (int i = 0; i < app.num_files; i++)
    g_free(app.filenames[i]);
  g_free(app.filenames);

  return status;
}
