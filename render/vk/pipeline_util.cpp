#include "pipeline_util.h"
#include "vulkan_context.h"
#include <android/log.h>

namespace dcore {

VkPipeline buildFullscreenPipeline(
        VulkanContext& ctx,
        const uint32_t* vsSpv, size_t vsSize,
        const uint32_t* fsSpv, size_t fsSize,
        VkPipelineLayout layout,
        VkFormat colorFormat,
        const VkPipelineColorBlendAttachmentState* blend,
        bool useAdvancedBlend,
        VkFormat depthFormat,
        bool depthTest) {

    VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    VkShaderModule vsMod = VK_NULL_HANDLE, fsMod = VK_NULL_HANDLE;
    mci.codeSize = vsSize; mci.pCode = vsSpv;
    VkResult r = vkCreateShaderModule(ctx.device(), &mci, nullptr, &vsMod);
    if (r != VK_SUCCESS) {
        // El código de error se registraba y se perdía: un SPIR-V corrupto
        // producía un efecto inerte sin ningún diagnóstico. Ahora se dice qué
        // pasó y dónde.
        ctx.checkResult(r, "buildFullscreenPipeline/vkCreateShaderModule(vs)");
        return VK_NULL_HANDLE;
    }
    mci.codeSize = fsSize; mci.pCode = fsSpv;
    r = vkCreateShaderModule(ctx.device(), &mci, nullptr, &fsMod);
    if (r != VK_SUCCESS) {
        ctx.checkResult(r, "buildFullscreenPipeline/vkCreateShaderModule(fs)");
        vkDestroyShaderModule(ctx.device(), vsMod, nullptr);
        return VK_NULL_HANDLE;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vsMod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fsMod;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    // sin vertex buffers: posiciones generadas de gl_VertexIndex en el shader

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1; // dinámicos

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.f;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineColorBlendAttachmentState opaque{};
    opaque.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    opaque.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = blend ? blend : &opaque;

    // Fase T: solo se llega acá con useAdvancedBlend=true si
    // VulkanContext::advancedBlendSupported() ya dio true (ver
    // Compositor::programFor) — el device tiene la extensión Y el bit
    // advancedBlendCoherentOperations habilitado, así que encadenar esto es
    // seguro. srcPremultiplied/dstPremultiplied en TRUE porque todo el
    // pipeline de este compositor ya trabaja premultiplicado (ver comentario
    // en blendAttachment). blendOverlap UNCORRELATED: no asumimos ninguna
    // relación conocida entre los canales de color de las dos capas (el
    // valor "seguro" por default según el spec cuando no se sabe).
    VkPipelineColorBlendAdvancedStateCreateInfoEXT advCb{
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_ADVANCED_STATE_CREATE_INFO_EXT};
    if (useAdvancedBlend) {
        advCb.srcPremultiplied = VK_TRUE;
        advCb.dstPremultiplied = VK_TRUE;
        advCb.blendOverlap = VK_BLEND_OVERLAP_UNCORRELATED_EXT;
        cb.pNext = &advCb;
    }

    VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;

    VkPipelineRenderingCreateInfo rendering{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &colorFormat;
    rendering.depthAttachmentFormat = depthFormat;

    // El estado de profundidad: sin attachment (los efectos) no se declara
    // nada; con attachment, la prueba se enciende solo en los pipelines del
    // z-buffer del 3D (en el resto la prueba y la escritura están apagadas:
    // el camino 2D no se toca).
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    ds.depthTestEnable = depthTest ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = depthTest ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;   // gana el más cercano
    ds.stencilTestEnable = VK_FALSE;

    VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pci.pNext = &rendering;
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vin;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dyn;
    pci.layout = layout;
    if (depthFormat != VK_FORMAT_UNDEFINED) pci.pDepthStencilState = &ds;

    VkPipeline pipe = VK_NULL_HANDLE;
    {
        // El caché de pipelines es COMPARTIDO por todos los dibujantes (el
        // visor y la cola de exportación): vkCreateGraphicsPipelines con él
        // es externo-sincronizada según el spec. Solo se pasa por aquí al
        // primer uso de un programa (el resto son aciertos del caché de
        // GpuEffectNode), así que el cerrojo no se retiene dibujando.
        const auto envio = ctx.submitLock();
        // El valor de retorno se descartaba: un shader que no compilaba, un
        // estado de pipeline incompatible o falta de memoria acababan en el
        // mismo "este efecto no hace nada", sin decir por qué.
        r = vkCreateGraphicsPipelines(ctx.device(), ctx.pipelineCache(), 1, &pci, nullptr, &pipe);
    }
    if (r != VK_SUCCESS) {
        ctx.checkResult(r, "buildFullscreenPipeline/vkCreateGraphicsPipelines");
        pipe = VK_NULL_HANDLE;
    }

    vkDestroyShaderModule(ctx.device(), vsMod, nullptr);
    vkDestroyShaderModule(ctx.device(), fsMod, nullptr);
    return pipe;
}

VkPipelineColorBlendAttachmentState blendAttachment(uint32_t mode, bool* isAdvanced) {
    if (isAdvanced) *isAdvanced = false;
    // todos premultiplicados: src ya viene multiplicado por su alpha
    VkPipelineColorBlendAttachmentState a{};
    a.blendEnable = VK_TRUE;
    a.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                       VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    a.colorBlendOp = VK_BLEND_OP_ADD;
    a.alphaBlendOp = VK_BLEND_OP_ADD;
    // Fase T, modos 6-12: VK_EXT_blend_operation_advanced. Los factores
    // src/dst se IGNORAN por el spec cuando colorBlendOp es uno de estos
    // valores (se dejan en ONE/ZERO por prolijidad, no tienen efecto). El
    // alpha sigue compositando "over" normal — la extensión solo reemplaza
    // la fórmula de COLOR, no la de alpha.
    //
    // El resto de los modos de After Effects (Tono, Saturación, Color,
    // Luminancia, Disolver, Dividir…) NO tienen operación de mezcla nativa:
    // se resuelven por el shader blend_composite.frag (ver
    // FrameRenderer::compositeVideoLayers).
    if (mode >= 6 && mode <= 12) {
        if (isAdvanced) *isAdvanced = true;
        a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
        a.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        switch (mode) {
            case 6:  a.colorBlendOp = VK_BLEND_OP_OVERLAY_EXT;     break;
            case 7:  a.colorBlendOp = VK_BLEND_OP_HARDLIGHT_EXT;   break;
            case 8:  a.colorBlendOp = VK_BLEND_OP_SOFTLIGHT_EXT;   break;
            case 9:  a.colorBlendOp = VK_BLEND_OP_COLORDODGE_EXT;  break;
            case 10: a.colorBlendOp = VK_BLEND_OP_COLORBURN_EXT;   break;
            case 11: a.colorBlendOp = VK_BLEND_OP_DIFFERENCE_EXT;  break;
            case 12: a.colorBlendOp = VK_BLEND_OP_EXCLUSION_EXT;   break;
        }
        return a;
    }
    switch (mode) {
        case 0: // Normal: src·1 + dst·(1-srcA)
            a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case 1: // Add: src + dst
            a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            break;
        case 2: // Multiply: src·dst
            a.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case 3: // Screen: src + dst·(1-src)
            a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case 4: // Darken: min(src, dst) por canal — VK_BLEND_OP_MIN ignora los factores
            a.colorBlendOp = VK_BLEND_OP_MIN;
            a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.alphaBlendOp = VK_BLEND_OP_ADD; // alpha sigue compositando normal (over)
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
        case 5: // Lighten: max(src, dst) por canal
            a.colorBlendOp = VK_BLEND_OP_MAX;
            a.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            a.alphaBlendOp = VK_BLEND_OP_ADD;
            a.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            a.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            break;
    }
    return a;
}

} // namespace dcore
