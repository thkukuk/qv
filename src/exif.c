// SPDX-License-Identifier: GPL-2.0-or-later

#include "config.h"

#include <libexif/exif-data.h>

#include "basics.h"
#include "qv.h"
#include "exif.h"

void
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

void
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

