#pragma once

#include "platform-window-utils.h"
#include "display-config.h"
#include <QObject>

class WindowCropper : public QObject {
    Q_OBJECT

public:
    explicit WindowCropper(QObject* parent = nullptr);
    ~WindowCropper();

    // Apply cropping to a window based on crop region and display bounds
    bool applyCropping(const WindowHandle& handle, 
                      const CropRegion& cropRegion,
                      const QRect& displayBounds);

    // Remove cropping (restore full window)
    bool removeCropping(const WindowHandle& handle);

private:
    WindowHandle m_lastHandle;
    CropRegion m_lastCropRegion;
};

