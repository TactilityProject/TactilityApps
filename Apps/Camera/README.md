# Camera

Shows the live image of the camera and saves photos as JPEG files.

## Requirements

A camera device (`CAMERA_TYPE`) that is started before the app opens. Its driver can be part of the firmware or come from a kernel module in an app package. The app uses the first camera that it finds, and shows "No camera found" without one. When the camera doesn't start or stops working, it shows "Camera unavailable" until the app is opened again.

## Controls

- **Capture** (toolbar): saves a photo.
- **Flash** (toolbar): turns the flash on or off. Only shown when the camera has a flash.
- **Close** (toolbar): exits the app.

## Storage

Photos are saved in the app's user data directory as `<date>_<time>_<number>.jpg`.
