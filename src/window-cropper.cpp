#include "window-cropper.h"
#include <QDebug>

WindowCropper::WindowCropper(QObject* parent)
    : QObject(parent)
{
}

WindowCropper::~WindowCropper()
{
}

bool WindowCropper::applyCropping(const WindowHandle& handle, 
                                  const CropRegion& cropRegion,
                                  const QRect& displayBounds)
{
    if (!handle.isValid()) {
        qWarning() << "Invalid window handle for cropping";
        return false;
    }
    
    if (!cropRegion.isValid()) {
        qWarning() << "Invalid crop region";
        return false;
    }
    
    // Calculate actual crop region relative to display
    QRect actualCrop(
        displayBounds.x() + cropRegion.x,
        displayBounds.y() + cropRegion.y,
        cropRegion.width,
        cropRegion.height
    );
    
    // Apply cropping using platform utilities
    bool success = PlatformWindowUtils::cropWindow(handle, actualCrop);
    
    if (success) {
        m_lastHandle = handle;
        m_lastCropRegion = cropRegion;
    }
    
    return success;
}

bool WindowCropper::removeCropping(const WindowHandle& handle)
{
    if (!handle.isValid()) {
        return false;
    }
    
    // Remove cropping by setting full window region
    QRect fullBounds = PlatformWindowUtils::getWindowBounds(handle);
    if (fullBounds.isValid()) {
        return PlatformWindowUtils::cropWindow(handle, fullBounds);
    }
    
    return false;
}

