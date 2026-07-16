#include "VisionWorker.hpp"

// ── GStreamer ─────────────────────────────────────────────────────────────────
// (headers already included via VisionWorker.hpp)

// ── RKNN ─────────────────────────────────────────────────────────────────────
#include <rknn_api.h>

// ── Standard ──────────────────────────────────────────────────────────────────
#include <cstring>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <cmath>
#include <vector>
#include <algorithm>
#include <set>

// -- YOLOv5 constants (matching demo postprocess.h) -----
static constexpr int YOLO_CLASS_NUM  = 80;
static constexpr int YOLO_PROP_BOX_SIZE = 5 + YOLO_CLASS_NUM;  // 85
static constexpr int YOLO_MAX_DETECT  = 64;

// Anchor sets for three output heads.
static constexpr int ANCHOR0[6] = {10, 13, 16, 30, 33, 23};
static constexpr int ANCHOR1[6] = {30, 61, 62, 45, 59, 119};
static constexpr int ANCHOR2[6] = {116, 90, 156, 198, 373, 326};

// -- Helper utilities -----

static inline float deqnt_i8_to_f32(int8_t qnt, int32_t zp, float scale) {
    return ((float)qnt - (float)zp) * scale;
}

static inline int8_t qnt_f32_to_i8(float f32, int32_t zp, float scale) {
    float dst = (f32 / scale) + (float)zp;
    return (int8_t)(dst < -128.0f ? -128 : (dst > 127.0f ? 127 : dst));
}

static inline float iou(float xmin0, float ymin0, float xmax0, float ymax0,
                        float xmin1, float ymin1, float xmax1, float ymax1)
{
    float w = std::max(0.0f, std::min(xmax0, xmax1) - std::max(xmin0, xmin1));
    float h = std::max(0.0f, std::min(ymax0, ymax1) - std::max(ymin0, ymin1));
    float inter = w * h;
    float area0 = (xmax0 - xmin0) * (ymax0 - ymin0);
    float area1 = (xmax1 - xmin1) * (ymax1 - ymin1);
    float uni = (area0 + area1 - inter);
    return uni <= 0.0f ? 0.0f : inter / uni;
}

// -- Construction / Destruction -----

VisionWorker::VisionWorker(QObject *parent)
    : QObject(parent)
{
    gst_init(nullptr, nullptr);
    loadLabels();
}

VisionWorker::~VisionWorker()
{
    stop();

    if (rknn_ctx_ != 0) {
        rknn_destroy(rknn_ctx_);
        rknn_ctx_ = 0;
    }

    if (pipeline_) {
        gst_object_unref(pipeline_);
        pipeline_ = nullptr;
    }
}

// -- Labels -----

void VisionWorker::loadLabels()
{
    if (!labels_path_.empty()) {
        std::ifstream file(labels_path_);
        if (file.is_open()) {
            std::string line;
            while (std::getline(file, line)) {
                if (!line.empty())
                    labels_.push_back(line);
            }
            file.close();
            if (!labels_.empty()) {
                std::cout << "[Vision] Loaded " << labels_.size()
                          << " labels from " << labels_path_ << std::endl;
                return;
            }
        }
    }
    labels_ = kCocoNames;
    std::cout << "[Vision] Using built-in COCO label set (" << labels_.size()
              << " classes)" << std::endl;
}

// -- Public slots -----

void VisionWorker::start()
{
    if (running_.load()) return;

    if (!initRknn()) {
        emit errorOccurred("Failed to initialize RKNN runtime");
        return;
    }

    if (!initGstreamer()) {
        emit errorOccurred("Failed to initialize GStreamer pipeline");
        return;
    }

    running_.store(true);
    emit stateChanged("Running");

    gst_element_set_state(pipeline_, GST_STATE_PLAYING);

    std::cout << "[Vision] Pipeline started: "
              << config_.device << " "
              << config_.width << "×" << config_.height
              << " @" << config_.fps << " fps" << std::endl;
}

void VisionWorker::stop()
{
    if (!running_.exchange(false)) return;

    if (pipeline_) {
        gst_element_set_state(pipeline_, GST_STATE_NULL);

        GstBus *bus = gst_element_get_bus(pipeline_);
        if (bus) {
            gst_bus_timed_pop_filtered(bus, GST_SECOND,
                                       static_cast<GstMessageType>(GST_MESSAGE_ERROR | GST_MESSAGE_EOS));
            gst_object_unref(bus);
        }
    }

    emit stateChanged("Stopped");
    std::cout << "[Vision] Pipeline stopped." << std::endl;
}

// -- RKNN initialization -----

bool VisionWorker::initRknn()
{
    if (model_path_.empty()) {
        std::cerr << "[Vision] No RKNN model path set." << std::endl;
        return false;
    }

    std::ifstream model_file(model_path_, std::ios::binary | std::ios::ate);
    if (!model_file.is_open()) {
        std::cerr << "[Vision] Cannot open RKNN model: " << model_path_ << std::endl;
        return false;
    }
    size_t model_size = static_cast<size_t>(model_file.tellg());
    model_file.seekg(0, std::ios::beg);
    auto model_data = std::make_unique<uint8_t[]>(model_size);
    model_file.read(reinterpret_cast<char *>(model_data.get()), model_size);
    model_file.close();

    rknn_context ctx = 0;
    int ret = rknn_init(&ctx, model_data.get(), model_size,
                        static_cast<uint32_t>(RKNN_FLAG_PRIOR_MEDIUM), nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_init failed with error: " << ret << std::endl;
        return false;
    }
    rknn_ctx_ = ctx;

    rknn_input_output_num io_num;
    ret = rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &io_num, sizeof(io_num));
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_query (IO_NUM) failed: " << ret << std::endl;
        return false;
    }
    std::cout << "[Vision] Model has " << io_num.n_input << " inputs, "
              << io_num.n_output << " outputs" << std::endl;

    rknn_tensor_attr input_attr{};
    input_attr.index = 0;
    ret = rknn_query(ctx, RKNN_QUERY_INPUT_ATTR, &input_attr, sizeof(input_attr));
    if (ret == RKNN_SUCC) {
        model_input_width_  = input_attr.dims[2];
        model_input_height_ = input_attr.dims[1];
        model_channel_      = input_attr.dims[3];
        std::cout << "[Vision] Model input dims: "
                  << model_input_width_ << "×" << model_input_height_
                  << " ×" << model_channel_ << std::endl;
    }

    if (npu_core_mask_ != 0) {
        ret = rknn_set_core_mask(ctx, static_cast<rknn_core_mask>(npu_core_mask_));
        if (ret != RKNN_SUCC) {
            std::cerr << "[Vision] rknn_set_core_mask warning: " << ret << std::endl;
        }
    }

    std::cout << "[Vision] RKNN initialized successfully." << std::endl;
    return true;
}

// -- GStreamer pipeline -----

bool VisionWorker::initGstreamer()
{


    std::ostringstream pipe_desc;
    pipe_desc << "v4l2src device=" << config_.device
              << " ! video/x-raw,format=NV12,width=" << config_.width
              << ",height=" << config_.height
              << ",framerate=" << config_.fps << "/1"
              << " ! queue ! "
              << "videoconvert ! videoscale ! "
              << "video/x-raw,format=BGR,width=" << model_input_width_
              << ",height=" << model_input_height_
              << " ! queue ! "
              << "appsink name=appsink emit-signals=true "
              << "max-buffers=2 drop=true sync=false";

    std::string desc_str = pipe_desc.str();
    std::cout << "[Vision] GStreamer pipeline: " << desc_str << std::endl;

    GstElement *pipeline = gst_parse_launch(desc_str.c_str(), nullptr);
    if (!pipeline) {
        std::cerr << "[Vision] Failed to parse GStreamer pipeline" << std::endl;
        return false;
    }
    pipeline_ = pipeline;

    app_sink_ = gst_bin_get_by_name(GST_BIN(pipeline_), "appsink");
    if (!app_sink_) {
        std::cerr << "[Vision] Failed to get appsink element" << std::endl;
        return false;
    }

    GstAppSinkCallbacks callbacks{};
    callbacks.new_sample = on_sample_static;
    gst_app_sink_set_callbacks(GST_APP_SINK(app_sink_), &callbacks, this, nullptr);

    GstCaps *caps = gst_caps_new_simple("video/x-raw",
                                         "format", G_TYPE_STRING, "BGR",
                                         "width",  G_TYPE_INT, model_input_width_,
                                         "height", G_TYPE_INT, model_input_height_,
                                         nullptr);
    gst_app_sink_set_caps(GST_APP_SINK(app_sink_), caps);
    gst_caps_unref(caps);

    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// GStreamer callbacks (static → instance)
// ═════════════════════════════════════════════════════════════════════════════

GstFlowReturn VisionWorker::on_sample_static(GstAppSink *appsink, gpointer user_data)
{
    auto *self = static_cast<VisionWorker *>(user_data);
    GstSample *sample = gst_app_sink_pull_sample(appsink);
    if (!sample) return GST_FLOW_ERROR;
    GstFlowReturn ret = self->on_sample(sample);
    gst_sample_unref(sample);
    return ret;
}

gboolean VisionWorker::on_bus_message_static(GstBus *bus, GstMessage *msg, gpointer user_data)
{
    auto *self = static_cast<VisionWorker *>(user_data);
    return self->on_bus_message(msg);
}

// -- Frame processing -----

GstFlowReturn VisionWorker::on_sample(GstSample *sample)
{
    if (!running_.load()) return GST_FLOW_OK;

    GstBuffer *buffer = gst_sample_get_buffer(sample);
    if (!buffer) return GST_FLOW_OK;

    GstMapInfo map;
    if (!gst_buffer_map(buffer, &map, GST_MAP_READ))
        return GST_FLOW_OK;

    int frame_num = frame_count_.fetch_add(1);

    // Create QImage (BGR->RGB swap).
    QImage frame_qimage(map.data, model_input_width_, model_input_height_,
                        model_input_width_ * 3, QImage::Format_RGB888);
    QImage rgb_image = frame_qimage.rgbSwapped().copy();
    emit frameReady(rgb_image);

    // Run NPU inference every N frames.
    if (config_.inference_interval > 0 &&
        (frame_num % config_.inference_interval) == 0) {
        runNpuInference(map.data, model_input_width_, model_input_height_);
    }

    gst_buffer_unmap(buffer, &map);
    return GST_FLOW_OK;
}

gboolean VisionWorker::on_bus_message(GstMessage *msg)
{
    switch (GST_MESSAGE_TYPE(msg)) {
    case GST_MESSAGE_ERROR: {
        gchar *debug;
        GError *err;
        gst_message_parse_error(msg, &err, &debug);
        emit errorOccurred(QString("GStreamer error: %1").arg(err->message));
        g_error_free(err);
        g_free(debug);
        break;
    }
    case GST_MESSAGE_EOS:
        emit stateChanged("End of stream");
        break;
    default:
        break;
    }
    return TRUE;
}

// ═════════════════════════════════════════════════════════════════════════════
// Decode one YOLOv5 output head.
// ═════════════════════════════════════════════════════════════════════════════

static int decode_head(const float *data, int grid_h, int grid_w, int stride,
                       const int *anchors, float conf_thresh,
                       std::vector<float> &boxes,
                       std::vector<float> &obj_probs,
                       std::vector<int>   &class_ids)
{
    int grid_len = grid_h * grid_w;
    int valid    = 0;

    for (int a = 0; a < 3; a++) {
        for (int iy = 0; iy < grid_h; iy++) {
            for (int ix = 0; ix < grid_w; ix++) {
                int base = (a * YOLO_PROP_BOX_SIZE * grid_len) + (iy * grid_w + ix);

                float box_obj = data[base + 4 * grid_len];
                if (box_obj < conf_thresh) continue;

                // YOLOv5 decode (pre-sigmoid transform).
                float dx = data[base];
                float dy = data[base + 1 * grid_len];
                float dw = data[base + 2 * grid_len];
                float dh = data[base + 3 * grid_len];

                float box_x = (dx * 2.0f - 0.5f + (float)ix) * (float)stride;
                float box_y = (dy * 2.0f - 0.5f + (float)iy) * (float)stride;
                float box_w = (dw * 2.0f) * (dw * 2.0f) * (float)anchors[a * 2];
                float box_h = (dh * 2.0f) * (dh * 2.0f) * (float)anchors[a * 2 + 1];

                box_x -= box_w / 2.0f;
                box_y -= box_h / 2.0f;

                int   max_id   = 0;
                float max_prob = data[base + 5 * grid_len];
                for (int k = 1; k < YOLO_CLASS_NUM; k++) {
                    float p = data[base + (5 + k) * grid_len];
                    if (p > max_prob) { max_prob = p; max_id = k; }
                }

                float final_prob = max_prob * box_obj;
                if (final_prob < conf_thresh) continue;

                boxes.push_back(box_x);
                boxes.push_back(box_y);
                boxes.push_back(box_w);
                boxes.push_back(box_h);
                obj_probs.push_back(final_prob);
                class_ids.push_back(max_id);
                valid++;
            }
        }
    }
    return valid;
}

// ═════════════════════════════════════════════════════════════════════════════
// Decode int8 quantized output (RKNN raw int8, manual dequant).
// ═════════════════════════════════════════════════════════════════════════════

static int decode_head_int8(const int8_t *data, int grid_h, int grid_w,
                            int stride, const int *anchors,
                            float conf_thresh, int32_t zp, float scale,
                            std::vector<float> &boxes,
                            std::vector<float> &obj_probs,
                            std::vector<int>   &class_ids)
{
    int grid_len = grid_h * grid_w;
    int valid    = 0;
    int8_t thres_i8 = qnt_f32_to_i8(conf_thresh, zp, scale);

    for (int a = 0; a < 3; a++) {
        for (int iy = 0; iy < grid_h; iy++) {
            for (int ix = 0; ix < grid_w; ix++) {
                int base = (a * YOLO_PROP_BOX_SIZE * grid_len) + (iy * grid_w + ix);
                int8_t box_confidence = data[base + 4 * grid_len];
                if (box_confidence < thres_i8) continue;

                float dx = deqnt_i8_to_f32(data[base], zp, scale);
                float dy = deqnt_i8_to_f32(data[base + 1 * grid_len], zp, scale);
                float dw = deqnt_i8_to_f32(data[base + 2 * grid_len], zp, scale);
                float dh = deqnt_i8_to_f32(data[base + 3 * grid_len], zp, scale);

                float box_x = (dx * 2.0f - 0.5f + (float)ix) * (float)stride;
                float box_y = (dy * 2.0f - 0.5f + (float)iy) * (float)stride;
                float box_w = (dw * 2.0f) * (dw * 2.0f) * (float)anchors[a * 2];
                float box_h = (dh * 2.0f) * (dh * 2.0f) * (float)anchors[a * 2 + 1];
                box_x -= box_w / 2.0f;
                box_y -= box_h / 2.0f;

                int   max_id   = 0;
                int8_t max_prob_i8 = data[base + 5 * grid_len];
                for (int k = 1; k < YOLO_CLASS_NUM; k++) {
                    int8_t p = data[base + (5 + k) * grid_len];
                    if (p > max_prob_i8) { max_prob_i8 = p; max_id = k; }
                }
                if (max_prob_i8 < thres_i8) continue;

                float final_prob = deqnt_i8_to_f32(max_prob_i8, zp, scale)
                                 * deqnt_i8_to_f32(box_confidence, zp, scale);
                if (final_prob < conf_thresh) continue;

                boxes.push_back(box_x); boxes.push_back(box_y);
                boxes.push_back(box_w); boxes.push_back(box_h);
                obj_probs.push_back(final_prob);
                class_ids.push_back(max_id);
                valid++;
            }
        }
    }
    return valid;
}

// ═════════════════════════════════════════════════════════════════════════════
// NPU inference + YOLOv5 post-process (int8 dequant, correct index).
// ═════════════════════════════════════════════════════════════════════════════

void VisionWorker::runNpuInference(const uint8_t *bgr_data, int w, int h)
{
    if (rknn_ctx_ == 0) return;
    (void)w; (void)h;

    // Set input.
    rknn_input inputs[1] = {};
    inputs[0].index        = 0;
    inputs[0].type         = RKNN_TENSOR_UINT8;
    inputs[0].fmt          = RKNN_TENSOR_NHWC;
    inputs[0].size         = static_cast<uint32_t>(model_input_width_ *
                                                    model_input_height_ * 3);
    inputs[0].buf          = const_cast<uint8_t *>(bgr_data);
    inputs[0].pass_through = 0;

    int ret = rknn_inputs_set(rknn_ctx_, 1, inputs);
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_inputs_set failed: " << ret << std::endl;
        return;
    }

    // Run inference.
    ret = rknn_run(rknn_ctx_, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_run failed: " << ret << std::endl;
        return;
    }

    // Query output count.
    rknn_input_output_num io_num;
    ret = rknn_query(rknn_ctx_, RKNN_QUERY_IN_OUT_NUM, &io_num, sizeof(io_num));
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_query IO_NUM failed: " << ret << std::endl;
        return;
    }

    int n_outputs = std::min<int>(io_num.n_output, 4);

    // Get raw int8 outputs.
    // Must set outputs[i].index = i, otherwise all fetch the same tensor.
    rknn_output outputs[4] = {};
    for (int i = 0; i < n_outputs; i++) {
        outputs[i].index       = i;
        outputs[i].want_float  = 0;
        outputs[i].is_prealloc = 0;
    }

    ret = rknn_outputs_get(rknn_ctx_, n_outputs, outputs, nullptr);
    if (ret != RKNN_SUCC) {
        std::cerr << "[Vision] rknn_outputs_get failed: " << ret << std::endl;
        return;
    }

    // Query quantization params per output head.
    int32_t out_zps[3]   = {-128, -128, -128};
    float   out_scales[3] = {1.0f, 1.0f, 1.0f};
    for (int i = 0; i < n_outputs && i < 3; i++) {
        rknn_tensor_attr attr{};
        attr.index = i;
        if (rknn_query(rknn_ctx_, RKNN_QUERY_OUTPUT_ATTR, &attr, sizeof(attr)) == RKNN_SUCC) {
            out_zps[i]    = attr.zp;
            out_scales[i] = attr.scale;
        }
    }

    // Decode all three output heads.
    std::vector<float> boxes;
    std::vector<float> obj_probs;
    std::vector<int>   class_ids;

    static const int strides[3] = {8, 16, 32};
    static const int *anchors_list[3] = {ANCHOR0, ANCHOR1, ANCHOR2};

    for (int i = 0; i < n_outputs && i < 3; i++) {
        if (!outputs[i].buf || outputs[i].size == 0) continue;
        int grid = model_input_height_ / strides[i];
        decode_head_int8(static_cast<const int8_t *>(outputs[i].buf),
                         grid, grid, strides[i], anchors_list[i],
                         conf_thresh_, out_zps[i], out_scales[i],
                         boxes, obj_probs, class_ids);
    }

    int valid_count = static_cast<int>(obj_probs.size());
    if (valid_count > 0) std::cout << "[Vision] detections: " << valid_count << std::endl;

    // ── NMS ──────────────────────────────────────────────────────────────────
    FrameDetections frame_dets;
    frame_dets.timestamp_ms = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()
        ).count());
    frame_dets.frame_width  = model_input_width_;
    frame_dets.frame_height = model_input_height_;

    if (valid_count > 0 && valid_count <= YOLO_MAX_DETECT * 4) {
        std::vector<int> idx(valid_count);
        for (int i = 0; i < valid_count; i++) idx[i] = i;
        std::sort(idx.begin(), idx.end(), [&](int a, int b) {
            return obj_probs[a] > obj_probs[b];
        });

        std::set<int> unique_classes(class_ids.begin(), class_ids.end());
        for (int c : unique_classes) {
            for (int i = 0; i < valid_count; i++) {
                if (idx[i] == -1 || class_ids[idx[i]] != c) continue;
                int n = idx[i];
                float x1 = boxes[n*4],   y1 = boxes[n*4+1];
                float x2 = boxes[n*4] + boxes[n*4+2];
                float y2 = boxes[n*4+1] + boxes[n*4+3];
                for (int j = i + 1; j < valid_count; j++) {
                    if (idx[j] == -1 || class_ids[idx[j]] != c) continue;
                    int m = idx[j];
                    if (iou(x1, y1, x2, y2,
                            boxes[m*4], boxes[m*4+1],
                            boxes[m*4] + boxes[m*4+2],
                            boxes[m*4+1] + boxes[m*4+3]) > nms_thresh_) {
                        idx[j] = -1;
                    }
                }
            }
        }

        for (int i = 0; i < valid_count && (int)frame_dets.detections.size() < YOLO_MAX_DETECT; i++) {
            if (idx[i] == -1) continue;
            int n = idx[i];
            Detection det;
            det.class_id   = class_ids[n];
            det.confidence = obj_probs[n];
            det.x = boxes[n*4] + boxes[n*4+2] / 2.0f;
            det.y = boxes[n*4+1] + boxes[n*4+3] / 2.0f;
            det.w = boxes[n*4+2];
            det.h = boxes[n*4+3];
            det.label = (class_ids[n] >= 0 && class_ids[n] < (int)labels_.size())
                            ? labels_[class_ids[n]]
                            : std::to_string(class_ids[n]);
            frame_dets.detections.push_back(det);
        }
    }

    std::cout << "[Vision] after NMS: " << frame_dets.detections.size() << std::endl;

    emit detectionsReady(frame_dets);

    rknn_outputs_release(rknn_ctx_, n_outputs, outputs);
}
