// Fixed HIDAPI 0.15.0 Windows backend exposes lengths internally only.
#include "windows/hid.c"
int compatible_reports(hid_device *device) {
  return device->input_report_length == 8101 &&
         device->output_report_length == 102;
}
