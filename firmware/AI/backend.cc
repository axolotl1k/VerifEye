#include "backend.h"
#include <new>
#include "tensorflow/lite/micro/micro_interpreter.h"
#include "tensorflow/lite/micro/micro_mutable_op_resolver.h"

namespace {
using Resolver = tflite::MicroMutableOpResolver<7>;
alignas(16) uint8_t tensor_arena[160 * 1024];
alignas(Resolver) uint8_t resolver_storage[sizeof(Resolver)];
alignas(tflite::MicroInterpreter) uint8_t interpreter_storage[sizeof(tflite::MicroInterpreter)];
tflite::MicroInterpreter *interpreter;
TfLiteTensor *input, *output;
}

void ai_initialize(inference_setup_t *setup)
{
    const auto *model = tflite::GetModel(ai_model);
    if (model->version() != TFLITE_SCHEMA_VERSION) {
        setup->init = INFERENCE_MODEL_ERROR;
        return;
    }
    auto *ops = new (resolver_storage) Resolver;
    if (ops->AddConv2D(tflite::Register_CONV_2D_INT8()) != kTfLiteOk ||
        ops->AddConcatenation() != kTfLiteOk ||
        ops->AddMaxPool2D(tflite::Register_MAX_POOL_2D_INT8()) != kTfLiteOk ||
        ops->AddMul(tflite::Register_MUL_INT8()) != kTfLiteOk ||
        ops->AddReshape() != kTfLiteOk ||
        ops->AddSoftmax(tflite::Register_SOFTMAX_INT8()) != kTfLiteOk ||
        ops->AddStridedSlice() != kTfLiteOk) {
        setup->init = INFERENCE_OPERATOR_ERROR;
        return;
    }
    interpreter = new (interpreter_storage) tflite::MicroInterpreter(
        model, *ops, tensor_arena, sizeof(tensor_arena));
    if (interpreter->initialization_status() != kTfLiteOk) {
        setup->init = INFERENCE_INIT_ERROR;
        return;
    }
    setup->init = INFERENCE_OK;
    if (interpreter->AllocateTensors() != kTfLiteOk) {
        setup->allocation = INFERENCE_ARENA_ERROR;
        return;
    }
    setup->arena_used = interpreter->arena_used_bytes();
    setup->allocation = INFERENCE_TENSOR_ERROR;
    if (interpreter->inputs_size() != 1 || interpreter->outputs_size() != 1) return;
    auto *in = interpreter->input(0);
    auto *out = interpreter->output(0);
    if (!in || !out || !in->data.int8 || !out->data.int8 ||
        in->type != kTfLiteInt8 || out->type != kTfLiteInt8 ||
        in->bytes != AI_INPUT_BYTES || out->bytes != INFERENCE_CLASSES ||
        in->dims->size != 4 || in->dims->data[0] != 1 || in->dims->data[1] != AI_INPUT_HEIGHT ||
        in->dims->data[2] != AI_INPUT_WIDTH || in->dims->data[3] != AI_INPUT_CHANNELS ||
        in->params.zero_point != AI_INPUT_ZERO_POINT || in->params.scale != 1.0f / 255.0f ||
        out->dims->size != 2 || out->dims->data[0] != 1 ||
        out->dims->data[1] != INFERENCE_CLASSES ||
        out->params.zero_point != AI_OUTPUT_ZERO_POINT || out->params.scale != AI_OUTPUT_SCALE) return;
    input = in;
    output = out;
    setup->allocation = INFERENCE_OK;
}

int8_t *ai_input(void) { return input ? input->data.int8 : nullptr; }
const int8_t *ai_output(void) { return output ? output->data.int8 : nullptr; }
inference_status_t ai_invoke(void)
{
    return input && interpreter->Invoke() == kTfLiteOk ? INFERENCE_OK : INFERENCE_INVOKE_ERROR;
}
