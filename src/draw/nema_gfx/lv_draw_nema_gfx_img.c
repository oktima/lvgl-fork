/**
 * MIT License
 *
 * -----------------------------------------------------------------------------
 * Copyright (c) 2008-24 Think Silicon Single Member PC
 * -----------------------------------------------------------------------------
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights to
 * use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of
 * the Software, and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next paragraph)
 * shall be included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
 * INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A
 * PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
 * HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
 * CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE
 * OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 */

/**
 * @file lv_draw_nema_gfx_img.c
 *
 */

/*********************
 *      INCLUDES
 *********************/
#include "lv_draw_nema_gfx.h"

#if LV_USE_NEMA_GFX


/**********************
 *  STATIC PROTOTYPES
 **********************/

static void _draw_nema_gfx_img(lv_draw_task_t * t, const lv_draw_image_dsc_t * dsc,
                               const lv_image_decoder_dsc_t * decoder_dsc, lv_draw_image_sup_t * sup,
                               const lv_area_t * img_coords, const lv_area_t * clipped_img_area);

static uint32_t lv_nemagfx_mask_cf_to_nema(lv_color_format_t cf);

/**********************
 *  STATIC VARIABLES
 **********************/

static float non_square_pixel_ratio = 1.f;

/**********************
 *  STATIC FUNCTIONS
 **********************/

static void _draw_nema_gfx_img(lv_draw_task_t * t, const lv_draw_image_dsc_t * dsc,
                               const lv_image_decoder_dsc_t * decoder_dsc, lv_draw_image_sup_t * sup,
                               const lv_area_t * img_coords, const lv_area_t * clipped_img_area)
{
    if(dsc->opa <= LV_OPA_MIN) return;

    lv_draw_nema_gfx_unit_t * draw_nema_gfx_unit = (lv_draw_nema_gfx_unit_t *)t->draw_unit;

    lv_layer_t * layer = t->target_layer;
    const lv_draw_buf_t * decoded = decoder_dsc->decoded;
    const lv_image_header_t * header = &decoded->header;

    bool masked = dsc->bitmap_mask_src != NULL;

    lv_area_t rel_clip_area;
    rel_clip_area = *clipped_img_area;
    lv_area_move(&rel_clip_area, -layer->buf_area.x1, -layer->buf_area.y1);

    bool has_transform = (dsc->rotation != 0 || dsc->scale_x != LV_SCALE_NONE || dsc->scale_y != LV_SCALE_NONE);
    bool recolor = (dsc->recolor_opa > LV_OPA_MIN);

    uint32_t tex_w = header->w;
    uint32_t tex_h = header->h;

    nema_set_clip(rel_clip_area.x1, rel_clip_area.y1, lv_area_get_width(&rel_clip_area),
                  lv_area_get_height(&rel_clip_area));

    lv_color_format_t dst_cf = layer->draw_buf->header.cf;
    uint32_t dst_nema_cf = lv_nemagfx_cf_to_nema(dst_cf);

    const void * src_buf = decoded->data;

    lv_color_format_t src_cf = header->cf;

    bool alpha_only = src_cf == LV_COLOR_FORMAT_A1 || src_cf == LV_COLOR_FORMAT_A2 ||
                      src_cf == LV_COLOR_FORMAT_A4 || src_cf == LV_COLOR_FORMAT_A8;

    uint32_t blending_mode = lv_nemagfx_blending_mode(dsc->blend_mode);

    /*The bitmap mask is applied by the stencil of the blit*/
    bool stencil = !has_transform && masked && !recolor &&
                   (dsc->bitmap_mask_src->header.cf == LV_COLOR_FORMAT_A8 ||
                    dsc->bitmap_mask_src->header.cf == LV_COLOR_FORMAT_L8);

    /*A premultiplied source, such as a layer, already carries its alpha in the color: it is composed without
     *premultiplying it again, and an opacity scales its color as well as its alpha*/
    bool premultiplied = src_cf == LV_COLOR_FORMAT_ARGB8888_PREMULTIPLIED ||
                         lv_draw_buf_has_flag(decoded, LV_IMAGE_FLAGS_PREMULTIPLIED);
    /*NEMA_BLOP_SRC_PREMULT premultiplies by the alpha of the texel before NEMA_BLOP_MODULATE_A scales it by the
     *opacity and before the stencil scales it by the mask, and NEMA_BLOP_RECOLOR overrides it: a straight image
     *drawn with an opacity, recolored or through the stencil keeps NEMA_BL_SIMPLE, right on an opaque destination
     *only. In a premultiplied layer the software renderer draws the ones with an opacity or recolored (see
     *nema_gfx_evaluate). Through the stencil this holds for an image with only alpha too; otherwise it takes its
     *color, premultiplied, from the texture mapping. It holds for the normal blending and for the fallback of the
     *unsupported blend modes, which both premultiply*/
    bool simple = !premultiplied && blending_mode == (NEMA_BL_SRC_OVER | NEMA_BLOP_SRC_PREMULT) &&
                  (stencil || (!alpha_only && (recolor || dsc->opa < 255)));
    if(premultiplied) {
        blending_mode &= ~NEMA_BLOP_SRC_PREMULT;
    }
    else if(simple) {
        blending_mode = NEMA_BL_SIMPLE;
    }

    uint32_t src_nema_cf = lv_nemagfx_cf_to_nema(src_cf);
    /* the stride should be computed internally for NEMA_TSC images and images missing a stride value */
    int32_t src_stride = (src_cf >= LV_COLOR_FORMAT_NEMA_TSC_START && src_cf <= LV_COLOR_FORMAT_NEMA_TSC_END)
                         || header->stride == 0 ? -1 : (int32_t)header->stride;

    int32_t stride = (dst_cf >= LV_COLOR_FORMAT_NEMA_TSC_START && dst_cf <= LV_COLOR_FORMAT_NEMA_TSC_END) ?
                     -1 : lv_area_get_width(&(layer->buf_area)) * lv_color_format_get_size(dst_cf);

    nema_bind_dst_tex((uintptr_t)NEMA_VIRT2PHYS(layer->draw_buf->data), lv_area_get_width(&(layer->buf_area)),
                      lv_area_get_height(&(layer->buf_area)), dst_nema_cf, stride);

    if(!LV_COLOR_FORMAT_IS_INDEXED(src_cf)) {
        nema_bind_src_tex((uintptr_t)(src_buf), tex_w, tex_h, src_nema_cf, src_stride,
                          dsc->antialias ? NEMA_FILTER_BL : NEMA_FILTER_PS);
    }
    else {
        nema_bind_lut_tex((uintptr_t)((uint8_t *)src_buf + LV_COLOR_INDEXED_PALETTE_SIZE(src_cf) * 4), tex_w, tex_h,
                          src_nema_cf, src_stride, NEMA_FILTER_PS, (uintptr_t)(src_buf), NEMA_BGRA8888);
        blending_mode |= NEMA_BLOP_LUT;
    }

    if(alpha_only) {
        /*An image with only alpha is drawn in its recolor, as the software renderer does. Its texels take the color
         *of the texture mapping, which the labels leave at the color of the last one drawn: without a recolor the
         *image would take that color, and NEMA_BLOP_RECOLOR would mix it in whenever the recolor is not opaque.
         *The color is multiplied by the opacity here: NEMA_BLOP_SRC_PREMULT premultiplies by the alpha of the texel
         *only, before NEMA_BLOP_MODULATE_A scales it. With NEMA_BL_SIMPLE the opacity scales the alpha only*/
        lv_color_t color = simple ? dsc->recolor : lv_color_mix(dsc->recolor, lv_color_black(), dsc->opa);
        nema_set_tex_color(nema_rgba(color.red, color.green, color.blue, 0xffU));
    }
    /*Guard for previous NemaGFX Version*/
#ifdef NEMA_BLOP_RECOLOR
    else if(recolor) {
        lv_color32_t col32 = lv_color_to_32(dsc->recolor, LV_OPA_MIX2(dsc->recolor_opa, dsc->opa));
        uint32_t color = nema_rgba(col32.red, col32.green, col32.blue, col32.alpha);
        nema_set_recolor_color(color);
        blending_mode |= NEMA_BLOP_RECOLOR;
    }
#endif

    if(dsc->opa < 255) {
        uint32_t rgba = ((uint32_t)dsc->opa << 24U) | ((uint32_t)dsc->opa << 16U) | ((uint32_t)dsc->opa << 8U) | ((
                                                                                                                      uint32_t)dsc->opa);
        nema_set_const_color(rgba);
        /*A premultiplied source needs its color modulated too*/
        blending_mode |= NEMA_BLOP_MODULATE_A;
        if(premultiplied) blending_mode |= NEMA_BLOP_MODULATE_RGB;
    }

    if(stencil) {
        blending_mode |= NEMA_BLOP_STENCIL_TXTY;
        const lv_image_dsc_t * mask = dsc->bitmap_mask_src;
        const uint8_t * mask_buf = mask->data;

        const lv_area_t * image_area;
        lv_area_t mask_area;
        if(lv_area_get_width(&dsc->image_area) < 0) image_area = img_coords;
        else image_area = &dsc->image_area;

        lv_area_set(&mask_area, 0, 0, dsc->bitmap_mask_src->header.w - 1, dsc->bitmap_mask_src->header.h - 1);
        lv_area_align(image_area, &mask_area, LV_ALIGN_CENTER, 0, 0);

        mask_buf += dsc->bitmap_mask_src->header.w * (img_coords->y1 - mask_area.y1) + (img_coords->x1 - mask_area.x1);

        nema_bind_tex(NEMA_TEX3, (uintptr_t)NEMA_VIRT2PHYS(mask_buf), mask->header.w, mask->header.h,
                      lv_nemagfx_mask_cf_to_nema(mask->header.cf),
                      mask->header.stride, NEMA_FILTER_BL);
    }

    nema_set_blend_blit(blending_mode);

    if(!has_transform) {
        nema_blit_rect((img_coords->x1 - layer->buf_area.x1),
                       (img_coords->y1 - layer->buf_area.y1), tex_w, tex_h);
    }
    else {
        /*Calculate the transformed points*/
        float x0 = (img_coords->x1 - layer->buf_area.x1);
        float y0 = (img_coords->y1 - layer->buf_area.y1);
        float x1 = x0 + tex_w  ;
        float y1 = y0;
        float x2 = x0 + tex_w  ;
        float y2 = y0 + tex_h;
        float x3 = x0          ;
        float y3 = y0 + tex_h;

        /*Untransformed image position, as x0 and y0 are overwritten with the transformed vertex*/
        float image_x = x0;
        float image_y = y0;

        nema_matrix3x3_t m;
        nema_mat3x3_load_identity(m);
        nema_mat3x3_translate(m, -x0, -y0);
        nema_mat3x3_translate(m, -(float)dsc->pivot.x, -(float)dsc->pivot.y);
        /*Scale along the image's axes, then rotate, as the software renderer and lv_image_buf_get_transformed_area()
         *do: the transforms apply in call order, so rotating first would scale along the screen's axes, and with
         *different horizontal and vertical scales the image would be distorted and clipped to the transformed area*/
        float scale_x = 1.f * dsc->scale_x / LV_SCALE_NONE;
        float scale_y = 1.f * dsc->scale_y / LV_SCALE_NONE;
        nema_mat3x3_scale(m, (float)scale_x, (float)scale_y);
        nema_mat3x3_rotate(m, (dsc->rotation / 10.0f)); /* angle is 1/10 degree */
        /*On a display with non-square pixels the panel widens the screen's axes, not the image's: once rotated,
         *the image is narrowed along the screen's axes by the same ratio, so that it gets its true shape back.
         *This leaves the image's axes no longer perpendicular in the framebuffer (a shear): a scale along the
         *image's own axes cannot produce it, as it always keeps them perpendicular*/
        if(dsc->rotation != 0 && non_square_pixel_ratio != 1.f) {
            if(non_square_pixel_ratio > 1.f) nema_mat3x3_scale(m, 1.f / non_square_pixel_ratio, 1.f);
            else nema_mat3x3_scale(m, 1.f, non_square_pixel_ratio);
        }
        nema_mat3x3_translate(m, (float)dsc->pivot.x, (float)dsc->pivot.y);
        nema_mat3x3_translate(m, x0, y0);

        /*Apply Transformation Matrix to Vertices*/
        nema_mat3x3_mul_vec(m, &x0, &y0);
        nema_mat3x3_mul_vec(m, &x1, &y1);
        nema_mat3x3_mul_vec(m, &x2, &y2);
        nema_mat3x3_mul_vec(m, &x3, &y3);

        if(dsc->rotation == 0 && dsc->scale_x > 0 && dsc->scale_y > 0) {
            /*Scale only: fitting the whole scaled texture to its quad renders wrong once the quad exceeds
             *about 2^23 square pixels, even if mostly clipped (e.g. the middle part of a stretched 9-slice),
             *so blit only the visible part of the quad.*/

            /*The visible part: the axis-aligned quad ((x0, y0) top-left, (x2, y2) bottom-right) clipped to
             *the clip area. rel_clip_area comes from the transformed area that LVGL rounds down to whole pixels:
             *on the left and top it can exceed the quad, where the default clamp wrap mode would repeat
             *the edge texels; on the right and bottom it can drop the last pixel, as for every draw unit.
             *Note: that last pixel (one column or row at most, when the edge's fraction is over 0.5) is lost
             *by the software renderer too; fixing it means rounding up in lv_image_buf_get_transformed_area(),
             *which all draw units and the image widget's invalidation share. Whether a one-pixel loss is worth
             *changing such shared code is an open question*/
            float quad_x1 = LV_MAX(x0, (float)rel_clip_area.x1);
            float quad_y1 = LV_MAX(y0, (float)rel_clip_area.y1);
            float quad_x2 = LV_MIN(x2, (float)(rel_clip_area.x2 + 1));
            float quad_y2 = LV_MIN(y2, (float)(rel_clip_area.y2 + 1));

            if(quad_x1 < quad_x2 && quad_y1 < quad_y2) {
                /*Destination to texel: the inverse of the transform above (destination point to untransformed
                 *point, then to texel), so the pixels drawn are the same.
                 *The return value is ignored: with both scales > 0 the matrix is invertible*/
                nema_mat3x3_invert(m);
                nema_mat3x3_translate(m, -image_x, -image_y);

                nema_blit_quad_m(quad_x1, quad_y1,
                                 quad_x2, quad_y1,
                                 quad_x2, quad_y2,
                                 quad_x1, quad_y2, m);
            }
        }
        else {
            nema_blit_quad_fit(x0, y0,
                               x1, y1,
                               x2, y2,
                               x3, y3);
        }
    }

    nema_cl_submit(&(draw_nema_gfx_unit->cl));

}

/*NemaGFX does mask operations with A8,A4,A2 and A1 formats*/
static uint32_t lv_nemagfx_mask_cf_to_nema(lv_color_format_t cf)
{
    switch(cf) {
        case LV_COLOR_FORMAT_A1:
            return NEMA_A1;
        case LV_COLOR_FORMAT_A2:
            return NEMA_A2;
        case LV_COLOR_FORMAT_A4:
            return NEMA_A4;
        case LV_COLOR_FORMAT_A8:
        case LV_COLOR_FORMAT_L8:
        default:
            break;
    }

    return NEMA_A8;
}

/**********************
 *   GLOBAL FUNCTIONS
 **********************/

void lv_draw_nema_gfx_set_non_square_pixel_ratio(float ratio)
{
    non_square_pixel_ratio = ratio;
}

void lv_draw_nema_gfx_img(lv_draw_task_t * t, const lv_draw_image_dsc_t * dsc, const lv_area_t * coords)
{
    /*The GPU reads the decoded image from the memory: clean the data cache after the CPU decodes it in RAM. The
     *decoder skips it for an image it uses directly*/
    const lv_image_decoder_args_t args = {
        .use_indexed = true,
        .flush_cache = true,
    };

    if(!dsc->tile) {
        lv_draw_image_normal_helper(t, dsc, coords, _draw_nema_gfx_img, &args);
    }
    else {
        lv_draw_image_tiled_helper(t, dsc, coords, _draw_nema_gfx_img, &args);
    }

}
#endif
