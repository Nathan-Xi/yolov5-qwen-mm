#ifndef DETECTION_HPP
#define DETECTION_HPP

#include <string>
#include <vector>
#include <cstdint>

// A single detection output from YOLOv5 post-processing.
struct Detection {
    int      class_id   = -1;    // Class index (0..79 for COCO)
    float    confidence = 0.0f;  // Objectness * class probability
    float    x = 0.0f, y = 0.0f;          // Center x, y (pixels)
    float    w = 0.0f, h = 0.0f;          // Box width, height (pixels)
    std::string label;                     // Human-readable class name

    // Bounding-box corners
    float left()   const noexcept { return x - w / 2.0f; }
    float top()    const noexcept { return y - h / 2.0f; }
    float right()  const noexcept { return x + w / 2.0f; }
    float bottom() const noexcept { return y + h / 2.0f; }
};

// A single frame's worth of detection results, plus timing info.
struct FrameDetections {
    uint64_t        timestamp_ms = 0;   // Monotonic capture timestamp
    int             frame_width  = 0;
    int             frame_height = 0;
    std::vector<Detection> detections;  // All valid detections in this frame

    bool empty() const noexcept { return detections.empty(); }
};

// COCO class names frequently used with YOLOv5.
// In production you may read this from a labels.txt file next to the model.
inline const std::vector<std::string> kCocoNames{
    "person", "bicycle", "car", "motorcycle", "airplane", "bus", "train",
    "truck", "boat", "traffic light", "fire hydrant", "stop sign",
    "parking meter", "bench", "bird", "cat", "dog", "horse", "sheep", "cow",
    "elephant", "bear", "zebra", "giraffe", "backpack", "umbrella", "handbag",
    "tie", "suitcase", "frisbee", "skis", "snowboard", "sports ball", "kite",
    "baseball bat", "baseball glove", "skateboard", "surfboard",
    "tennis racket", "bottle", "wine glass", "cup", "fork", "knife", "spoon",
    "bowl", "banana", "apple", "sandwich", "orange", "broccoli", "carrot",
    "hot dog", "pizza", "donut", "cake", "chair", "couch", "potted plant",
    "bed", "dining table", "toilet", "tv", "laptop", "mouse", "remote",
    "keyboard", "cell phone", "microwave", "oven", "toaster", "sink",
    "refrigerator", "book", "clock", "vase", "scissors", "teddy bear",
    "hair drier", "toothbrush"
};

#endif // DETECTION_HPP
