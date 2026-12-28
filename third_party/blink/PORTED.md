# What the engine takes from Chromium's source

Chromium is mostly under a BSD license, but its files don't all have the same one: what counts is the
header of each file. This list says which file of ours names which file of Chromium 161.0.8219.4, and what
the header of that file says. It was made on 27 December 2026 from the comments in our files, so it shows
what we say ourselves. A file that follows an original without a word about it is missing here.

Whoever takes something over from Chromium reads the header first. Files under the LGPL are not ported
anymore: write such code from the standard and from what Chromium does.

## Copied files under the LGPL

`html.css` and `quirks.css` in this folder are unmodified copies, under the GNU Library General Public
License, version 2 or later (`LICENSE.LGPL-2`). `engine/style/ua_css.blood` and
`engine/style/ua_tables.blood` are generated from them and are under the same license.

## Files that follow originals under the LGPL

The originals below are under the GNU Library General Public License, version 2 or later
(`LICENSE.LGPL-2`). Those with * are offered under the LGPL 2.1 or later (`LICENSE.LGPL-2.1`), the
Mozilla Public License 1.1 or the GPL 2, at the choice of whoever uses them.

How close our code is differs. Some functions follow the original step by step, others only get to the
same result, and some comments just say where a rule comes from. Where a part is a translation of its original,
the license of the original holds for that part, and not our MIT license. "Lines" is the length of
those functions whose comments name a function of the original. A dash means that only the top of the file or a
line within names it.

Paths are below `third_party/blink/renderer/`, unless they start with `net/`.

| Our file | Lines | Original |
|---|---|---|
| `agent/driver/print.blood` | – | `core/frame/local_frame.cc` |
| `engine/css/color.blood` | 6 | `core/layout/layout_theme.cc` |
| `engine/css/control_states.blood` | 7 | `core/html/forms/html_button_element.cc`, `core/html/forms/html_form_control_element.cc`, `core/html/forms/html_option_element.cc` |
| `engine/css/form_states.blood` | 15 | `core/css/selector_checker.cc`, `core/html/forms/html_form_element.cc`, `core/html/forms/html_input_element.cc`, `core/html/html_element.cc` |
| `engine/css/matcher.blood` | – | `core/css/selector_checker.cc` |
| `engine/css/media_text.blood` | – | `core/css/media_list.cc` |
| `engine/css/selector.blood` | 6 | `core/css/selector_checker.cc` |
| `engine/css/selector_text.blood` | – | `core/css/css_selector.cc` |
| `engine/css/states.blood` | 10 | `core/html/forms/html_label_element.cc`, `core/html/html_element.cc` |
| `engine/css/unsplit.blood` | 102 | `core/css/style_property_serializer.cc` |
| `engine/css/validity.blood` | 100 | `core/html/forms/email_input_type.cc`, `core/html/forms/html_input_element.cc`, `core/html/forms/html_select_element.cc`, `core/html/forms/html_text_area_element.cc`, `core/html/forms/input_type.cc`, `core/html/forms/listed_element.cc`, `core/html/forms/step_range.cc` |
| `engine/dom/controls.blood` | 40 | `core/html/forms/file_input_type.cc`, `core/html/forms/html_input_element.cc`, `core/html/forms/html_text_area_element.cc` |
| `engine/dom/date_fields.blood` | 24 | `core/html/forms/type_ahead.cc` |
| `engine/dom/form_owners.blood` | 47 | `core/html/forms/html_form_element.cc`, `core/html/forms/listed_element.cc`, `core/html/html_image_element.cc` |
| `engine/dom/gauge.blood` | 5 | `core/html/forms/html_input_element.cc`, `core/html/html_meter_element.cc`, `core/html/html_progress_element.cc` |
| `engine/dom/grafts.blood` | – | `core/svg/svg_resource_document_content.cc` |
| `engine/dom/points.blood` | – | `core/dom/range.cc` |
| `engine/dom/values.blood` | 55 | `core/html/forms/file_input_type.cc`, `core/html/forms/html_option_element.cc`, `core/html/forms/html_select_element.cc`, `core/html/forms/input_type.cc`, `core/html/forms/step_range.cc` |
| `engine/edit/nodes.blood` | 5 | `core/layout/layout_text.cc` |
| `engine/html/decoder.blood` | 13 | `core/html/parser/text_resource_decoder.cc` |
| `engine/html/xml.blood` | – | `core/xml/parser/xml_document_parser.cc` |
| `engine/html/xml_serialize.blood` | – | `core/xml/xml_serializer.cc` |
| `engine/image/probe.blood` | 9 | `platform/image-decoders/image_decoder.cc` |
| `engine/inspect/ax.blood` | 6 | `core/html/forms/html_input_element.cc` |
| `engine/layout/alt.blood` | 6 | `core/html/forms/html_input_element.cc`, `core/html/html_image_element.cc` |
| `engine/layout/anchored.blood` | 24 | `core/paint/paint_layer_stacking_node.cc`\* |
| `engine/layout/boxes.blood` | – | `core/layout/layout_object.cc` |
| `engine/layout/build.blood` | 83 | `core/dom/layout_tree_builder.cc`, `core/html/html_details_element.cc`, `core/html/html_html_element.cc`, `core/layout/layout_inline.cc`, `core/layout/layout_view.cc`, `core/style/computed_style.cc` |
| `engine/layout/columns/strip.blood` | 1 | `core/layout/layout_box.cc` |
| `engine/layout/control.blood` | 109 | `core/layout/forms/layout_text_control.cc`, `core/layout/layout_box.cc`, `core/layout/layout_object.cc` |
| `engine/layout/first_letter.blood` | 82 | `core/dom/first_letter_pseudo_element.cc` |
| `engine/layout/inline/collect.blood` | 16 | `core/layout/layout_text.cc` |
| `engine/layout/inline/ellipsis.blood` | 5 | `core/html/forms/html_input_element.cc` |
| `engine/layout/inline/emphasis.blood` | 7 | `core/style/computed_style.cc` |
| `engine/layout/inline/first_line.blood` | – | `core/layout/layout_object.cc` |
| `engine/layout/inline/initial_letter.blood` | – | `core/css/resolver/style_resolver.cc` |
| `engine/layout/inline/look.blood` | 24 | `core/layout/layout_inline.cc`, `core/style/computed_style.cc` |
| `engine/layout/lists/lists.blood` | – | `core/layout/layout_quote.cc` |
| `engine/layout/lists/marker.blood` | – | `core/css/resolver/style_adjuster.cc`, `core/style/computed_style.cc` |
| `engine/layout/replaced.blood` | 34 | `core/layout/layout_replaced.cc` |
| `engine/layout/scroll.blood` | 61 | `core/layout/layout_box.cc`, `core/layout/layout_object.cc`, `core/paint/paint_layer_scrollable_area.cc`\* |
| `engine/layout/table/table_grid.blood` | – | `core/html/html_table_cell_element.cc`, `core/html/html_table_col_element.cc` |
| `engine/layout/table/wrap.blood` | – | `core/layout/layout_object.cc` |
| `engine/net/cookies.blood` | 69 | `net/cookies/canonical_cookie.cc`\*, `net/cookies/cookie_monster.cc`\*, `net/cookies/parsed_cookie.cc`\* |
| `engine/page/base_select.blood` | 41 | `core/html/forms/html_option_element.cc`, `core/html/forms/html_select_element.cc` |
| `engine/page/blocking.blood` | – | `core/css/style_element.cc` |
| `engine/page/bubble.blood` | 21 | `core/html/forms/input_type.cc`, `core/html/forms/listed_element.cc` |
| `engine/page/caret.blood` | 23 | `core/html/forms/text_control_element.cc` |
| `engine/page/cssom.blood` | – | `core/css/css_style_sheet.cc` |
| `engine/page/custom.blood` | 13 | `core/html/forms/listed_element.cc` |
| `engine/page/dates.blood` | 11 | `core/html/forms/html_input_element.cc` |
| `engine/page/form_names.blood` | – | `core/html/forms/html_form_controls_collection.cc`, `core/html/forms/html_form_element.cc` |
| `engine/page/forms.blood` | 127 | `core/html/forms/file_input_type.cc`, `core/html/forms/html_form_control_element.cc`, `core/html/forms/html_form_control_element_with_state.cc`, `core/html/forms/html_form_element.cc`, `core/html/forms/html_input_element.cc`, `core/html/forms/html_option_element.cc`, `core/html/forms/html_select_element.cc`, `core/html/forms/text_control_element.cc` |
| `engine/page/fullscreen.blood` | 24 | `core/fullscreen/fullscreen.cc` |
| `engine/page/geometry.blood` | 53 | `core/events/mouse_event.cc`, `core/layout/layout_box.cc` |
| `engine/page/grafts.blood` | – | `core/svg/svg_resource_document_content.cc`, `core/svg/svg_use_element.cc` |
| `engine/page/image_map.blood` | 64 | `core/html/html_anchor_element.cc`, `core/html/html_area_element.cc`, `core/html/html_image_element.cc`, `core/html/html_map_element.cc`, `core/layout/hit_test_result.cc` |
| `engine/page/images.blood` | 60 | `core/html/html_image_element.cc`, `core/layout/layout_object.cc`, `core/loader/image_loader.cc` |
| `engine/page/imports.blood` | – | `core/css/style_rule_import.cc`, `core/css/style_sheet_contents.cc` |
| `engine/page/inline.blood` | – | `core/dom/element.cc` |
| `engine/page/input.blood` | 42 | `core/css/resolver/style_resolver.cc`, `core/events/mouse_event.cc`, `core/html/forms/html_form_control_element.cc`, `core/html/forms/html_option_element.cc`, `core/html/html_element.cc` |
| `engine/page/interest.blood` | 75 | `core/dom/element.cc` |
| `engine/page/lazy.blood` | 7 | `core/loader/image_loader.cc` |
| `engine/page/lights.blood` | – | `core/editing/layout_selection.cc` |
| `engine/page/load.blood` | 15 | `core/css/css_style_sheet.cc`, `core/html/forms/html_option_element.cc` |
| `engine/page/mirrors.blood` | 7 | `core/html/forms/html_select_element.cc` |
| `engine/page/observe.blood` | 6 | `core/layout/layout_box.cc` |
| `engine/page/offset.blood` | 74 | `core/layout/layout_box_model_object.cc`, `core/layout/layout_object.cc` |
| `engine/page/phone.blood` | 27 | `core/html/html_meta_element.cc`, `core/page/viewport_description.cc` |
| `engine/page/picking.blood` | – | `core/html/forms/select_type.cc`, `core/html/forms/type_ahead.cc` |
| `engine/page/preload.blood` | – | `platform/loader/fetch/resource_fetcher.cc` |
| `engine/page/radios.blood` | 42 | `core/html/forms/html_input_element.cc`, `core/html/forms/radio_button_group_scope.cc`, `core/html/forms/radio_input_type.cc` |
| `engine/page/range_rects.blood` | – | `core/dom/range.cc`, `core/layout/layout_text.cc` |
| `engine/page/resizing.blood` | 36 | `core/paint/paint_layer_scrollable_area.cc`\*, `core/style/computed_style.cc` |
| `engine/page/resolved.blood` | 6 | `core/css/resolver/style_adjuster.cc` |
| `engine/page/rides.blood` | 12 | `core/html/html_anchor_element.cc` |
| `engine/page/scroll.blood` | 49 | `core/frame/local_frame_view.cc`, `core/html/html_area_element.cc`, `core/paint/paint_layer_scrollable_area.cc`\* |
| `engine/page/smil.blood` | 6 | `core/svg/svg_animation_element.cc` |
| `engine/page/smil_kinds.blood` | 5 | `core/svg/svg_element.cc` |
| `engine/page/snap.blood` | 59 | `core/frame/local_frame_view.cc` |
| `engine/page/submit.blood` | 4 | `core/html/forms/html_text_area_element.cc`, `core/html/html_element.cc`, `platform/network/form_data_encoder.cc` |
| `engine/page/svg_query.blood` | 24 | `core/svg/svg_graphics_element.cc` |
| `engine/page/top_layer.blood` | 35 | `core/html/html_details_element.cc`, `core/html/html_element.cc` |
| `engine/page/touch.blood` | 20 | `core/css/resolver/style_adjuster.cc` |
| `engine/paint/background.blood` | 7 | `core/layout/layout_box.cc` |
| `engine/paint/box.blood` | 28 | `core/style/computed_style.cc` |
| `engine/paint/caret.blood` | – | `core/layout/layout_theme.cc` |
| `engine/paint/hit.blood` | 85 | `core/layout/hit_test_location.cc`, `core/layout/layout_object.cc`, `core/paint/paint_layer.cc`\* |
| `engine/paint/image.blood` | 46 | `core/layout/layout_replaced.cc` |
| `engine/paint/layers.blood` | 5 | `core/style/fill_layer.cc` |
| `engine/paint/marks.blood` | 6 | `core/layout/layout_theme.cc` |
| `engine/paint/motion.blood` | 46 | `core/style/computed_style.cc` |
| `engine/paint/outside.blood` | – | `core/svg/svg_resource_document_content.cc` |
| `engine/paint/page.blood` | 91 | `core/layout/layout_box.cc`, `core/paint/theme_painter.cc`, `core/paint/theme_painter_default.cc` |
| `engine/paint/plan.blood` | 49 | `core/layout/layout_object.cc`, `core/paint/paint_layer.cc`\*, `core/paint/paint_layer_stacking_node.cc`\* |
| `engine/paint/references.blood` | 12 | `core/paint/paint_layer.cc`\* |
| `engine/paint/scene.blood` | – | `core/style/computed_style.cc` |
| `engine/paint/shadow.blood` | 4 | `core/style/shadow_data.cc` |
| `engine/paint/sheets.blood` | 22 | `core/layout/layout_box.cc` |
| `engine/paint/svg.blood` | 84 | `core/layout/svg/layout_svg_root.cc`, `core/layout/svg/svg_layout_support.cc`, `core/svg/svg_element.cc` |
| `engine/paint/svg_clip.blood` | 29 | `core/layout/svg/layout_svg_resource_clipper.cc` |
| `engine/paint/svg_file.blood` | 6 | `core/layout/svg/layout_svg_root.cc` |
| `engine/paint/svg_filter.blood` | 39 | `core/svg/graphics/filters/svg_filter_builder.cc`, `platform/graphics/filters/fe_component_transfer.cc`, `platform/graphics/filters/filter_effect.cc` |
| `engine/paint/svg_gradient.blood` | 26 | `core/layout/svg/layout_svg_resource_gradient.cc`, `core/svg/svg_gradient_element.cc`, `core/svg/svg_linear_gradient_element.cc` |
| `engine/paint/svg_image.blood` | 12 | `core/layout/svg/layout_svg_image.cc`, `core/svg/svg_preserve_aspect_ratio.cc`, `core/svg/svg_view_spec.cc` |
| `engine/paint/svg_parts.blood` | 25 | `core/layout/svg/layout_svg_resource_marker.cc`, `core/layout/svg/layout_svg_shape.cc` |
| `engine/paint/svg_pattern.blood` | – | `core/layout/svg/layout_svg_resource_pattern.cc` |
| `engine/paint/svg_query.blood` | 11 | `core/layout/layout_text.cc` |
| `engine/paint/svg_text.blood` | 25 | `core/layout/svg/layout_svg_text_path.cc` |
| `engine/paint/svg_view.blood` | 38 | `core/svg/svg_view_spec.cc` |
| `engine/paint/text.blood` | 10 | `platform/fonts/font_platform_data.cc` |
| `engine/paint/transform.blood` | – | `core/style/computed_style.cc` |
| `engine/paint/view.blood` | 6 | `core/layout/layout_inline.cc` |
| `engine/script/attr_ops.blood` | – | `core/dom/attr.cc`, `core/dom/element.cc` |
| `engine/script/base_picking.blood` | 48 | `core/html/forms/html_option_element.cc`, `core/html/forms/html_select_element.cc` |
| `engine/script/choosers.blood` | 41 | `core/html/forms/file_input_type.cc` |
| `engine/script/choosing.blood` | – | `core/html/forms/select_type.cc` |
| `engine/script/clipboard.blood` | – | `core/events/clipboard_event.cc` |
| `engine/script/control_attributes.blood` | 6 | `core/html/forms/html_form_control_element_with_state.cc` |
| `engine/script/cssom_ops.blood` | – | `core/css/css_style_sheet.cc` |
| `engine/script/dispatch.blood` | 6 | `core/html/forms/html_form_element.cc` |
| `engine/script/document_ops.blood` | – | `core/dom/document.cc`, `core/dom/dom_implementation.cc` |
| `engine/script/documents.blood` | – | `core/dom/dom_implementation.cc`, `core/xml/dom_parser.cc`, `core/xml/xml_serializer.cc` |
| `engine/script/element_ops.blood` | 7 | `core/dom/element.cc`, `core/html/html_element.cc` |
| `engine/script/elements_js.blood` | – | `core/html/html_image_element.cc`, `core/html/html_table_element.cc` |
| `engine/script/events.blood` | – | `core/dom/events/event_dispatcher.cc` |
| `engine/script/form_ops.blood` | 62 | `core/html/forms/html_form_element.cc`, `core/html/forms/html_input_element.cc`, `core/html/forms/html_option_element.cc`, `core/html/forms/html_options_collection.cc`, `core/html/forms/html_select_element.cc`, `core/html/forms/input_type.cc`, `core/html/forms/input_type_view.cc`, `core/html/forms/text_control_element.cc` |
| `engine/script/fragment.blood` | 6 | `core/frame/local_frame_view.cc` |
| `engine/script/fullscreen.blood` | 126 | `core/fullscreen/fullscreen.cc` |
| `engine/script/geometry_ops.blood` | – | `core/dom/element.cc`, `core/html/html_element.cc` |
| `engine/script/hyperlink_ops.blood` | – | `core/html/html_anchor_element.cc` |
| `engine/script/image_ops.blood` | – | `core/html/html_image_element.cc` |
| `engine/script/input.blood` | 102 | `core/html/forms/file_input_type.cc`, `core/html/forms/html_button_element.cc`, `core/html/forms/html_form_control_element_with_state.cc`, `core/html/forms/html_form_element.cc`, `core/html/forms/html_input_element.cc`, `core/html/forms/html_label_element.cc`, `core/html/forms/html_select_element.cc`, `core/html/forms/radio_input_type.cc`, `core/html/html_anchor_element.cc`, `core/html/html_element.cc` |
| `engine/script/input_ops.blood` | 20 | `core/events/mouse_event.cc`, `core/html/html_element.cc` |
| `engine/script/instruction_ops.blood` | – | `core/dom/processing_instruction.cc` |
| `engine/script/interest.blood` | 56 | `core/dom/element.cc`, `core/html/html_element.cc` |
| `engine/script/keys.blood` | – | `core/events/keyboard_event.cc` |
| `engine/script/legacy_events.blood` | – | `core/dom/document.cc` |
| `engine/script/list_ops.blood` | – | `core/dom/named_node_map.cc`, `core/dom/node_list.h`, `core/html/html_collection.cc` |
| `engine/script/markup_methods.blood` | – | `core/dom/element.cc`, `core/dom/node.cc` |
| `engine/script/markup_ops.blood` | 8 | `core/dom/element.cc`, `core/html/html_script_element.cc` |
| `engine/script/media_ops.blood` | – | `core/css/media_query_list.cc`, `core/css/media_query_matcher.cc` |
| `engine/script/navigator_ops.blood` | 5 | `core/frame/local_frame.cc` |
| `engine/script/net_js.blood` | – | `core/xmlhttprequest/xml_http_request.cc` |
| `engine/script/node_ops.blood` | – | `core/dom/node.cc` |
| `engine/script/observers.blood` | 6 | `core/frame/local_frame_view.cc` |
| `engine/script/plugins.blood` | – | `modules/plugins/dom_plugin_array.cc` |
| `engine/script/popups.blood` | 6 | `core/frame/local_frame.cc` |
| `engine/script/query_ops.blood` | – | `core/dom/container_node.cc` |
| `engine/script/range_ops.blood` | 6 | `core/dom/range.cc` |
| `engine/script/scripts.blood` | 53 | `core/script/script_loader.cc` |
| `engine/script/scroll_ops.blood` | – | `core/dom/element.cc` |
| `engine/script/selecting.blood` | 43 | `core/layout/hit_test_result.cc` |
| `engine/script/strangers.blood` | – | `core/dom/tree_scope_adopter.cc` |
| `engine/script/style_ops.blood` | 26 | `core/css/abstract_property_set_css_style_declaration.cc`, `core/css/css_computed_style_declaration.cc` |
| `engine/script/subframes.blood` | – | `core/html/html_frame_owner_element.cc` |
| `engine/script/submit.blood` | 60 | `core/html/forms/html_form_element.cc`, `core/html/forms/listed_element.cc`, `platform/network/form_data_encoder.cc` |
| `engine/script/svg_table.blood` | – | `core/svg/svg_element.cc` |
| `engine/script/text_ops.blood` | – | `core/dom/character_data.cc`, `core/dom/document_type.cc`, `core/dom/text.cc` |
| `engine/script/top_layer.blood` | 140 | `core/html/html_element.cc` |
| `engine/script/tree.blood` | – | `core/dom/container_node.cc`, `core/dom/node.cc` |
| `engine/script/typed_js.blood` | – | `core/css/css_style_rule.cc` |
| `engine/script/typing.blood` | 35 | `core/html/forms/input_type.cc`, `core/html/forms/text_control_element.cc` |
| `engine/script/walkers.blood` | – | `core/dom/node_iterator.cc`, `core/dom/tree_walker.cc` |
| `engine/smil/effect.blood` | – | `core/svg/svg_animation_element.cc` |
| `engine/style/adjust.blood` | 115 | `core/css/resolver/style_adjuster.cc` |
| `engine/style/anchored.blood` | – | `core/css/style_engine.cc` |
| `engine/style/apply.blood` | 5 | `core/style/computed_style.cc` |
| `engine/style/base_select.blood` | – | `core/html/forms/html_select_element.cc` |
| `engine/style/blend_transform.blood` | – | `platform/transforms/transform_operations.cc` |
| `engine/style/chance.blood` | – | `core/css/style_engine.cc` |
| `engine/style/containment.blood` | 15 | `core/layout/layout_box.cc`, `core/style/computed_style.cc` |
| `engine/style/counters/numbers.blood` | 27 | `core/css/counter_style.cc` |
| `engine/style/font_names.blood` | – | `core/css/style_engine.cc` |
| `engine/style/fonts.blood` | – | `core/css/font_size_functions.cc`, `core/css/resolver/font_builder.cc` |
| `engine/style/highlights.blood` | – | `core/css/resolver/style_resolver.cc` |
| `engine/style/hints.blood` | 8 | `core/html/html_image_element.cc` |
| `engine/style/incremental.blood` | – | `core/css/resolver/style_resolver.cc` |
| `engine/style/letters.blood` | – | `core/dom/first_letter_pseudo_element.cc` |
| `engine/style/lines.blood` | – | `core/layout/layout_object.cc` |
| `engine/style/locks.blood` | 7 | `core/css/resolver/style_adjuster.cc` |
| `engine/style/parts.blood` | 7 | `core/html/html_meter_element.cc`, `core/html/html_progress_element.cc` |
| `engine/style/print_computed.blood` | 5 | `core/css/resolver/style_adjuster.cc` |
| `engine/style/property_set.blood` | 20 | `core/css/css_property_value_set.cc`, `core/css/style_property_serializer.cc` |
| `engine/style/reach.blood` | – | `core/css/rule_feature_set.cc` |
| `engine/style/resolve.blood` | 16 | `core/css/resolver/style_resolver_state.cc`, `core/html/forms/html_input_element.cc`, `core/style/computed_style.cc` |
| `engine/style/rides.blood` | – | `core/css/resolver/style_adjuster.cc` |
| `engine/style/rules.blood` | – | `core/css/rule_set.cc` |
| `engine/style/slots.blood` | 6 | `core/html/html_details_element.cc` |
| `engine/style/styles.blood` | 14 | `core/html/html_quote_element.cc`, `core/layout/layout_box.cc` |
| `engine/style/svg_hints.blood` | 24 | `core/svg/svg_element.cc`, `core/svg/svg_tests.cc` |
| `engine/style/theme.blood` | 82 | `core/html/forms/html_input_element.cc`, `core/layout/layout_theme.cc` |
| `engine/style/transform.blood` | 41 | `core/css/resolver/transform_builder.cc`, `core/layout/layout_object.cc`, `core/style/computed_style.cc` |
| `engine/style/view.blood` | 6 | `core/css/style_engine.cc` |
| `engine/style/will_change.blood` | 12 | `core/style/computed_style.cc` |
| `engine/svg/affine.blood` | – | `core/svg/svg_transform_list.cc` |
| `engine/svg/path.blood` | – | `core/svg/svg_path_builder.cc`, `core/svg/svg_path_string_source.cc` |
| `engine/svg/scan.blood` | – | `core/svg/svg_parser_utilities.cc` |
| `engine/svg/segments.blood` | – | `core/svg/svg_path_blender.cc` |
| `engine/svg/vertices.blood` | 13 | `core/layout/svg/svg_marker_data.cc` |
| `engine/svg/view_box.blood` | – | `core/svg/svg_fit_to_view_box.cc`, `core/svg/svg_preserve_aspect_ratio.cc` |
| `engine/text/breaks.blood` | 4 | `platform/text/text_break_iterator.cc` |
| `engine/text/cases.blood` | – | `core/style/computed_style.cc` |
| `engine/text/special.blood` | 20 | `core/css/font_size_functions.cc` |
| `native/skia/nt_sk_canvas.cc` | 6 | `platform/graphics/filters/fe_component_transfer.cc` |

A line somewhere in our code also names these, all under the LGPL as well:
`core/css/style_attribute_mutation_scope.cc`, `core/html/forms/image_input_type.cc`,
`core/html/html_body_element.cc`, `core/layout/layout_block.cc`, `core/layout/layout_image.cc`,
`core/layout/layout_theme_default.cc`, `core/layout/pointer_events_hit_rules.cc`,
`core/layout/svg/layout_svg_hidden_container.cc`, `core/page/frame_tree.cc`, `core/svg/svg_marker_element.cc`,
`core/svg/svg_path_string_builder.cc`, `core/svg/svg_text_content_element.cc`, `platform/fonts/font.cc`,
`platform/fonts/mac/font_platform_data_mac.mm`, `platform/graphics/filters/fe_color_matrix.cc`,
`platform/graphics/filters/fe_convolve_matrix.cc`, `platform/graphics/path_traversal_state.cc`,
`platform/image-decoders/jpeg/jpeg_image_decoder.cc`\*.

The copyright holders that the headers of these originals name: Apple Inc, Lars Knoll, Antti Koivisto, Google Inc,
Dirk Mueller, Research In Motion Limited, Alexey Proskuryakov, Rob Buis, Torch Mobile Inc, Nikolas Zimmermann, Eric
Seidel, Nokia Corporation and/or its subsidiary(-ies), Samuel Weinig, Dirk Schulze, Allan Sandfeld Jensen, Peter
Kelly, Samsung Electronics, Nicholas Shanks, Code Aurora Forum, Apple Computer, Inc, The Chromium Authors, Torben
Weis, David Smith, Intel Corporation, Simon Hausmann, University of Szeged, Waldo Bastian, Alexander Kellett, Alp
Toker, Collabora Ltd, Frederik Holljen, Graham Dennis, Martin Jones, Motorola Mobility Inc, Netscape Communications
Corporation, Renata Hodovan, Tobias Anton, Adobe Systems Incorporated, Andrew Wellington, Cameron McCormack,
Kenneth Rohde Christiansen, The Karbon Developers, Alex Mathews, Brent Fulgham, Cosmin Truta, Daniel Bates,
Gunnstein Lye, Holger Hans Peter Freyther, Jeff Schiller, Julien Chaffraix, Michelangelo De Simone, Nokia Inc,
Patrick Gansterer, Sencha, Inc, Torch Mobile (Beijing) Co. Ltd, Zack Rusin,
Zoltan Herczeg.

## Originals under a BSD license

Our comments name these too, most often because our code follows them. Their headers either point to Chromium's
`LICENSE` in this folder or hold a BSD license with two or
three clauses themselves. Their copyright holders are The Chromium Authors, Google Inc, Apple Inc, Apple Computer,
Inc, Nokia Corporation and/or its subsidiary(-ies), Adobe Systems Incorporated, Alexey Proskuryakov, Igalia S.L,
Alp Toker, Research In Motion Limited, Intel Corporation, Motorola Mobility Inc, Nicholas Shanks, The Android Open
Source Project, Eric Seidel, Torch Mobile Inc, BlackBerry Limited, Company 100, Inc, Digia Plc. and/or its
subsidiary(-ies), Kimmo Kinnunen, Lars Knoll, Nikolas Zimmermann, Samsung Electronics, Torch Mobile (Beijing) Co.
Ltd, Torch Mobile, Inc, University of Szeged, Adam Barth, Andreas Kling, Antti Koivisto, Code Aurora Forum, Dirk
Mueller, Dirk Schulze, Ericsson AB, Graham Dennis, Koji Ishii, Kris Jordan, Nuanti Ltd, Opera Software ASA, Renata
Hodovan, Samuel Weinig, Zoltan Herczeg.

> Redistribution and use in source and binary forms, with or without modification, are permitted provided
> that the following conditions are met:
>
> 1. Redistributions of source code must retain the above copyright notice, this list of conditions and the
>    following disclaimer.
> 2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and
>    the following disclaimer in the documentation and/or other materials provided with the distribution.
> 3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or
>    promote products derived from this software without specific prior written permission.
>
> THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED
> WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A
> PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY
> DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
> PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
> CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE
> OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH
> DAMAGE.

- `base/allocator/partition_allocator/src/partition_alloc/`: random.h
- `base/allocator/partition_allocator/src/partition_alloc/partition_alloc_base/`: logging.h
- `base/allocator/partition_allocator/src/partition_alloc/partition_alloc_base/time/`: time.h
- `base/i18n/`: file_util_icu.cc
- `base/posix/`: sysctl.h
- `cc/animation/`: scroll_offset_animation_curve.cc
- `cc/base/`: tiling_data.cc
- `cc/input/`: scroll_snap_data.cc, snap_selection_strategy.cc
- `cc/layers/`: tile_size_calculator.cc
- `cc/paint/`: render_surface_filters.cc
- `cc/tiles/`: picture_layer_tiling.cc
- `cc/trees/`: sticky_position_constraint.cc
- `components/compression/`: compression.h
- `components/dbus/utils/`: types.h
- `components/embedder_support/`: user_agent_utils.cc
- `components/enterprise/common/`: strings.h
- `components/enterprise/connectors/core/cloud_content_scanning/`: common.h
- `components/input/`: touch_action_filter.cc
- `components/remote_cocoa/browser/`: window.h
- `components/webcrypto/`: jwk.cc
- `components/webcrypto/algorithms/`: aes.h, ec.h, rsa.h
- `content/browser/cache_storage/`: cache_storage_cache.cc
- `content/browser/devtools/protocol/`: webauthn_handler.cc
- `content/browser/renderer_host/`: ancestor_throttle.cc, navigation_request.cc,
  view_transition_commit_deferring_condition.cc
- `content/browser/service_worker/`: service_worker_main_resource_loader.cc
- `content/browser/worker_host/`: shared_worker_service_impl.cc
- `net/base/`: filename_util_icu.cc, mime_sniffer.cc
- `net/http/`: http_auth_cache.cc, http_auth_controller.cc, http_auth_handler_digest.cc,
  http_content_disposition.cc, http_response_headers.cc
- `net/websockets/`: websocket_basic_handshake_stream.cc, websocket_deflate_parameters.cc,
  websocket_extension_parser.cc
- `services/network/cors/`: preflight_result.cc
- `services/network/public/cpp/`: unencoded_digests.cc, web_sandbox_flags.cc, x_frame_options_parser.cc
- `services/network/public/cpp/orb/`: orb_impl.cc, orb_sniffers.cc
- `skia/config/`: SkUserConfig.h
- `third_party/blink/common/mime_util/`: mime_util.cc
- `third_party/blink/renderer/bindings/core/v8/`: binding_security.cc, js_event_handler_for_content_attribute.cc,
  script_controller.cc, script_promise_property.h, v8_wasm_response_extensions.cc
- `third_party/blink/renderer/core/animation/`: animation.cc, animation_effect.cc,
  basic_shape_interpolation_functions.cc, css_font_size_adjust_interpolation_type.cc,
  css_font_style_interpolation_type.cc, css_font_variation_settings_interpolation_type.cc,
  css_gap_length_list_interpolation_type.cc, css_length_interpolation_type.cc, css_paint_interpolation_type.cc,
  css_shape_interpolation_type.cc, css_text_decoration_inset_interpolation_type.cc, deferred_timeline.cc,
  element_animations.cc, interpolable_color.cc, interpolable_font_palette.cc, interpolable_grid_track_list.cc,
  interpolable_length.cc, keyframe_effect_model.cc, path_interpolation_functions.cc, scroll_snapshot_timeline.cc,
  scroll_timeline.cc, timeline_range.cc, timing_calculations.cc, view_timeline.cc
- `third_party/blink/renderer/core/animation/css/`: css_animations.cc, css_keyframe_effect_model.cc
- `third_party/blink/renderer/core/clipboard/`: data_object.cc, data_transfer.cc, data_transfer_access_policy.h,
  data_transfer_item.cc, data_transfer_item_list.cc
- `third_party/blink/renderer/core/css/`: container_query_evaluator.cc, counter_style_map.cc,
  counters_attachment_context.cc, css_attr_type.cc, css_color_mix_value.cc, css_container_rule.cc,
  css_font_face_src_value.cc, css_font_family_value.cc, css_font_feature_values_map.cc, css_font_selector.cc,
  css_function_rule.cc, css_gradient_value.cc, css_grouping_rule.cc, css_image_set_option_value.cc,
  css_image_set_value.cc, css_light_dark_value_pair.cc, css_math_expression_node.cc, css_math_function_value.cc,
  css_numeric_literal_value.cc, css_palette_mix_value.cc, css_position_try_descriptors.cc, css_property_rule.cc,
  css_scope_rule.cc, css_segmented_font_face.cc, css_style_declaration.cc, css_syntax_definition.cc,
  css_syntax_string_parser.cc, css_to_length_conversion_data.cc, css_unparsed_declaration_value.cc,
  css_unresolved_color_value.cc, css_value.cc, css_value_clamping_utils.cc, css_variable_data.cc, cssom_utils.cc,
  font_face.cc, font_face_cache.cc, font_face_set.cc, font_face_set_document.cc, font_face_set_load_event.cc,
  media_query_evaluator.cc, media_query_exp.cc, out_of_flow_data.cc, property_registration.cc,
  scroll_state_query_snapshot.cc, selector_query.cc, style_color.cc, style_containment_scope.cc,
  style_environment_variables.cc, style_rule_counter_style.cc, style_rule_font_feature_values.cc,
  try_tactic_transform.h, try_value_flips.cc, ua_counter_style_map.cc
- `third_party/blink/renderer/core/css/cssom/`: caret_position.cc, computed_style_property_map.cc,
  css_math_invert.cc, css_numeric_sum_value.h, css_numeric_value_type.cc, css_style_value.cc, css_unit_values.h
- `third_party/blink/renderer/core/css/parser/`: at_rule_counter_style_descriptor_parser.cc,
  at_rule_descriptor_parser.cc, at_rule_font_palette_values_descriptor_parser.cc, container_query_parser.cc,
  css_if_parser.cc, css_parser_fast_paths.cc, css_parser_impl.cc, css_property_parser.cc, css_selector_parser.cc,
  css_tokenizer.cc, css_variable_parser.cc, sizes_attribute_parser.cc, sizes_math_function_parser.cc
- `third_party/blink/renderer/core/css/properties/`: computed_style_utils.cc, css_color_function_parser.cc,
  css_direction_aware_resolver.cc, css_parsing_utils.cc, css_property.cc, css_property.h
- `third_party/blink/renderer/core/css/properties/longhands/`: longhands_custom.cc
- `third_party/blink/renderer/core/css/properties/shorthands/`: shorthands_custom.cc
- `third_party/blink/renderer/core/css/resolver/`: cascade_origin.h, cascade_priority.h, scoped_style_resolver.cc,
  style_builder_converter.cc, style_cascade.cc
- `third_party/blink/renderer/core/display_lock/`: display_lock_context.cc, display_lock_document_state.cc,
  display_lock_utilities.cc
- `third_party/blink/renderer/core/dom/`: abort_controller.cc, abort_signal.cc, abstract_range.cc,
  child_list_mutation_scope.cc, column_pseudo_element.cc, css_pseudo_element.cc, dataset_dom_string_map.cc,
  dom_exception.cc, dom_string_map.cc, dom_token_list.cc, element_data.cc, element_data.h, flat_tree_traversal.h,
  focusgroup_flags.cc, frame_request_callback_collection.cc, invoker_data.h, layout_tree_builder_traversal.cc,
  mutation_observer.cc, observable.cc, pseudo_element.cc, quota_exceeded_error.cc, scroll_button_pseudo_element.cc,
  scroll_marker_group_data.cc, scroll_marker_group_pseudo_element.cc, scroll_marker_pseudo_element.cc,
  shadow_root.cc, slot_assignment.cc, static_range.cc, tree_scope.cc, user_action_element_traversal.h
- `third_party/blink/renderer/core/dom/events/`: custom_event.cc, event_path.cc, event_target.cc
- `third_party/blink/renderer/core/editing/`: caret_display_item_client.cc, compare_positions.cc, dom_selection.cc,
  editing_behavior.cc, editing_strategy.cc, editing_style.cc, editing_utilities.cc, editor.cc,
  element_inner_text.cc, frame_selection.cc, local_caret_rect.cc, position.cc, position_iterator.cc,
  position_units_paragraph.cc, selection_adjuster.cc, selection_controller.cc, visible_position.cc,
  visible_selection.cc, visible_units.cc, visible_units_line.cc
- `third_party/blink/renderer/core/editing/commands/`: apply_block_element_command.cc, apply_style_command.cc,
  break_blockquote_command.cc, clipboard_commands.cc, composite_edit_command.cc, create_link_command.cc,
  delete_selection_command.cc, editor_command.cc, format_block_command.cc, indent_outdent_command.cc,
  insert_commands.cc, insert_line_break_command.cc, insert_list_command.cc, insert_paragraph_separator_command.cc,
  insert_text_command.cc, remove_format_command.cc, replace_selection_command.cc, simplify_markup_command.cc,
  style_commands.cc, typing_command.cc, undo_stack.cc, unlink_command.cc
- `third_party/blink/renderer/core/editing/ime/`: input_method_controller.cc
- `third_party/blink/renderer/core/editing/iterators/`: text_iterator.cc
- `third_party/blink/renderer/core/editing/serializers/`: markup_accumulator.cc, markup_formatter.cc, serialization.cc
- `third_party/blink/renderer/core/editing/state_machines/`: backspace_state_machine.cc
- `third_party/blink/renderer/core/events/`: error_event.cc, pointer_event.cc, pointer_event_util.cc,
  touch_event.cc, touch_event_context.cc
- `third_party/blink/renderer/core/execution_context/`: execution_context.cc
- `third_party/blink/renderer/core/fetch/`: body.cc, response.cc
- `third_party/blink/renderer/core/fileapi/`: file.cc, file_list.cc, file_reader.cc
- `third_party/blink/renderer/core/fragment_directive/`: text_directive.cc, text_fragment_anchor.cc,
  text_fragment_finder.cc
- `third_party/blink/renderer/core/frame/`: animation_frame_timing_monitor.cc, bar_prop.cc, dom_window.cc,
  frame_view.cc, history.cc, history_util.cc, local_dom_window.cc, location.cc, page_scale_constraints.cc,
  page_scale_constraints_set.cc, performance_monitor.cc, post_layout_snapshot_client.cc, root_frame_viewport.cc,
  screen.cc, user_activation.cc, visual_viewport.cc, web_frame_widget_impl.cc
- `third_party/blink/renderer/core/frame/csp/`: content_security_policy.cc, csp_directive_list.cc
- `third_party/blink/renderer/core/geometry/`: dom_matrix.cc, dom_matrix_read_only.cc, dom_point.cc, dom_quad.cc,
  dom_rect.cc, dom_rect_read_only.cc
- `third_party/blink/renderer/core/highlight/`: highlight.cc, highlight_registry.cc, highlight_style_utils.cc
- `third_party/blink/renderer/core/html/`: anchor_element_utils.cc, blocking_attribute.cc, html_dialog_element.cc,
  html_image_fallback_helper.cc, html_no_script_element.cc, html_slot_element.cc, html_unknown_element.cc,
  image_document.cc, lazy_load_frame_observer.cc, link_style.cc, list_item_ordinal.cc, text_document.cc,
  window_name_collection.cc
- `third_party/blink/renderer/core/html/canvas/`: canvas_font_cache.cc, html_canvas_element.cc, image_data.cc,
  text_metrics.cc
- `third_party/blink/renderer/core/html/closewatcher/`: close_watcher.cc
- `third_party/blink/renderer/core/html/custom/`: custom_element_registry.cc, element_internals.cc
- `third_party/blink/renderer/core/html/forms/`: color_input_type.cc, date_time_edit_element.cc,
  date_time_field_element.cc, date_time_numeric_field_element.cc, date_time_symbolic_field_element.cc,
  form_data.cc, html_output_element.cc, html_selected_content_element.cc, internal_popup_menu.cc,
  multiple_fields_temporal_input_type_view.cc, number_input_type.cc, option_list.cc, radio_node_list.cc,
  range_input_type.cc, search_input_type.cc, slider_thumb_element.cc, spin_button_element.cc,
  text_field_input_type.cc
- `third_party/blink/renderer/core/html/media/`: autoplay_policy.cc, html_media_element.cc,
  lazy_load_media_observer.cc
- `third_party/blink/renderer/core/html/parser/`: html_construction_site.cc, html_document_parser.cc,
  html_element_stack.cc, html_formatting_element_list.cc, html_meta_charset_parser.cc, html_preload_scanner.cc,
  html_resource_preloader.cc, html_srcset_parser.cc, html_stack_item.h, html_tokenizer.cc, html_tree_builder.cc,
  patch.cc, text_resource_decoder_builder.cc
- `third_party/blink/renderer/core/html/track/`: html_track_element.cc, text_track.cc
- `third_party/blink/renderer/core/imagebitmap/`: image_bitmap.cc, image_bitmap_source.cc
- `third_party/blink/renderer/core/input/`: boundary_event_dispatcher.cc, event_handler.cc, gesture_manager.cc,
  keyboard_event_manager.cc, mouse_event_manager.cc, pointer_event_manager.cc, scroll_manager.cc, touch.cc,
  touch_event_manager.cc, touch_list.cc
- `third_party/blink/renderer/core/inspector/`: inspector_dom_debugger_agent.cc, inspector_network_agent.cc,
  worker_inspector_controller.cc
- `third_party/blink/renderer/core/intersection_observer/`: intersection_geometry.cc, intersection_observer.cc
- `third_party/blink/renderer/core/layout/`: absolute_utils.cc, anchor_evaluator_impl.cc, anchor_map.cc,
  anchor_position_scroll_data.cc, block_layout_algorithm.cc, block_node.cc, box_fragment_builder.cc,
  break_appeal.h, column_gap_accumulator.cc, column_layout_algorithm.cc, constraint_space.cc,
  constraint_space_builder.h, early_break.h, floats_utils.cc, fragment_builder.cc, fragmentation_utils.cc,
  frame_set_layout_algorithm.cc, ink_overflow.cc, layout_block_flow.cc, layout_shift_tracker.cc,
  layout_theme_font_provider.cc, layout_view_transition_content.cc, layout_view_transition_root.cc,
  length_utils.cc, line_clamp_data.cc, logical_box_fragment.cc, out_of_flow_layout_part.cc,
  physical_box_fragment.cc, physical_fragment.cc, scroll_anchor.cc, scrollable_overflow_calculator.cc,
  selection_state.cc, text_decoration_offset.cc
- `third_party/blink/renderer/core/layout/exclusions/`: exclusion_space.cc, layout_opportunity.cc
- `third_party/blink/renderer/core/layout/flex/`: flex_item.h, flex_layout_algorithm.cc, flex_line_breaker.cc,
  line_flexer.cc
- `third_party/blink/renderer/core/layout/forms/`: fieldset_layout_algorithm.cc, layout_fieldset.cc,
  layout_text_control_single_line.cc
- `third_party/blink/renderer/core/layout/gap/`: multicol_gap_geometry.cc
- `third_party/blink/renderer/core/layout/geometry/`: layout_unit_diffuser.h, margin_strut.cc, physical_rect.cc,
  transform_state.cc, writing_mode_converter.cc
- `third_party/blink/renderer/core/layout/grid/`: grid_baseline_accumulator.h, grid_item.cc,
  grid_layout_algorithm.cc, grid_layout_utils.cc, grid_line_resolver.cc, grid_named_line_collection.cc,
  grid_placement.cc, grid_sizing_tree.cc, grid_track_collection.cc, grid_track_sizing_algorithm.cc, layout_grid.cc
- `third_party/blink/renderer/core/layout/inline/`: fragment_item.cc, hyphen_result.cc, initial_letter_utils.cc,
  inline_box_state.cc, inline_cursor.cc, inline_item.cc, inline_item_result.cc, inline_item_result_ruby_column.h,
  inline_items_builder.cc, inline_layout_algorithm.cc, inline_node.cc, justification_utils.cc,
  line_break_candidate.cc, line_breaker.cc, line_info.cc, line_truncator.cc, line_widths.cc,
  logical_line_builder.cc, logical_line_item.cc, paragraph_line_breaker.cc, physical_line_box_fragment.cc,
  ruby_utils.cc, score_line_breaker.cc, text_auto_space.cc, text_fit_utils.cc, used_font.cc
- `third_party/blink/renderer/core/layout/list/`: layout_list_marker_image.cc, layout_outside_list_marker.cc,
  list_marker.cc, unpositioned_list_marker.cc
- `third_party/blink/renderer/core/layout/shapes/`: box_shape.cc, ellipse_shape.cc, polygon_shape.cc,
  raster_shape.cc, shape.cc, shape_outside_info.cc
- `third_party/blink/renderer/core/layout/svg/`: layout_svg_foreign_object.cc, layout_svg_rect.cc,
  layout_svg_text.cc, svg_text_layout_algorithm.cc, svg_text_layout_attributes_builder.cc
- `third_party/blink/renderer/core/layout/table/`: layout_table.cc, layout_table_row.cc, layout_table_section.cc,
  table_borders.cc, table_layout_algorithm.cc, table_layout_algorithm_types.cc, table_layout_utils.cc,
  table_node.cc, table_row_layout_algorithm.cc, table_section_layout_algorithm.cc
- `third_party/blink/renderer/core/loader/`: base_fetch_context.cc, cookie_jar.cc, document_loader.cc,
  form_submission.cc, frame_loader.cc, http_refresh_scheduler.cc, mixed_content_checker.cc, ping_loader.cc,
  preload_helper.cc, render_blocking_resource_manager.cc
- `third_party/blink/renderer/core/messaging/`: message_channel.cc, message_port.cc
- `third_party/blink/renderer/core/navigation_api/`: navigate_event.cc, navigation_activation.h, navigation_api.cc
- `third_party/blink/renderer/core/offscreencanvas/`: offscreen_canvas.cc
- `third_party/blink/renderer/core/page/`: chrome_client_impl.cc, create_window.cc, drag_controller.cc,
  focus_controller.cc, focusgroup_controller.cc, focusgroup_controller_utils.cc, pointer_lock_controller.cc,
  validation_message_client_impl.cc, validation_message_overlay_delegate.cc
- `third_party/blink/renderer/core/page/scrolling/`: element_fragment_anchor.cc, snap_coordinator.cc,
  sticky_position_scrolling_constraints.cc
- `third_party/blink/renderer/core/paint/`: background_image_geometry.cc, border_shape_painter.cc,
  border_shape_utils.cc, box_background_paint_context.cc, box_border_painter.cc, box_fragment_painter.cc,
  box_painter.cc, box_painter_base.cc, clip_path_clipper.cc, contoured_border_geometry.cc, css_mask_painter.cc,
  decoration_line_painter.cc, embedded_content_painter.cc, fieldset_paint_info.cc, filter_effect_builder.cc,
  gap_decorations_painter.cc, geometry_box_utils.cc, highlight_overlay.cc, highlight_painter.cc,
  hit_testing_transform_state.cc, image_painter.cc, inline_box_fragment_painter.cc, line_relative_rect.cc,
  nine_piece_image_grid.cc, nine_piece_image_painter.cc, object_painter.cc, outline_painter.cc, paint_flags.h,
  paint_layer_painter.cc, paint_property_tree_builder.cc, replaced_painter.cc, rounded_inner_rect_clipper.cc,
  scrollable_area_painter.cc, svg_image_painter.cc, svg_mask_painter.cc, svg_model_object_painter.cc,
  svg_object_painter.cc, svg_root_painter.cc, table_painters.cc, text_decoration_info.cc,
  text_decoration_painter.cc, text_fragment_painter.cc, text_painter.cc, view_painter.cc
- `third_party/blink/renderer/core/paint/compositing/`: compositing_reason_finder.cc
- `third_party/blink/renderer/core/paint/timing/`: image_paint_timing_detector.cc,
  largest_contentful_paint_calculator.cc, text_paint_timing_detector.cc
- `third_party/blink/renderer/core/resize_observer/`: resize_observation.cc, resize_observer.cc
- `third_party/blink/renderer/core/sanitizer/`: sanitizer.cc
- `third_party/blink/renderer/core/scheduler/`: dom_scheduler.cc, dom_timer.cc, scripted_idle_task_controller.cc
- `third_party/blink/renderer/core/script/`: html_parser_script_runner.cc, module_map.cc, script_runner.cc,
  script_scheduling_type.h
- `third_party/blink/renderer/core/scroll/`: programmatic_scroll_animator.cc, scroll_animator.cc,
  scroll_into_view_util.cc, scrollable_area.cc, scrollbar_theme.cc
- `third_party/blink/renderer/core/streams/`: pipe_to_engine.cc, transform_stream.cc, writable_stream.cc
- `third_party/blink/renderer/core/style/`: applied_text_decoration.cc, basic_shapes.cc, border_edge.cc,
  default_anchor_data.h, shape_value.h, style_image.cc, style_ray.cc, style_shape.cc, style_will_change_data.h,
  text_decoration_thickness.cc, transform_origin.h
- `third_party/blink/renderer/core/svg/`: svg_animated_length.cc, svg_geometry_element.cc
- `third_party/blink/renderer/core/svg/animation/`: smil_time_container.cc, svg_smil_element.cc
- `third_party/blink/renderer/core/svg/graphics/`: svg_image.cc
- `third_party/blink/renderer/core/timing/`: layout_shift.cc, performance_observer.cc, window_performance.cc
- `third_party/blink/renderer/core/timing/event_timing/`: responsiveness_metrics.cc
- `third_party/blink/renderer/core/trustedtypes/`: trusted_html.cc, trusted_html_parser_options.h,
  trusted_script.cc, trusted_types_util.cc
- `third_party/blink/renderer/core/url/`: dom_origin.cc, url.cc
- `third_party/blink/renderer/core/url_pattern/`: url_pattern.cc
- `third_party/blink/renderer/core/view_transition/`: dom_view_transition.cc, view_transition.cc,
  view_transition_pseudo_element_base.cc, view_transition_style_builder.cc, view_transition_style_tracker.cc,
  view_transition_supplement.cc, view_transition_type_set.cc
- `third_party/blink/renderer/core/workers/`: dedicated_worker.cc, shared_worker.cc, worker_global_scope.cc
- `third_party/blink/renderer/core/xml/parser/`: xml_errors.cc
- `third_party/blink/renderer/modules/accessibility/`: ax_node_object.cc, ax_object.cc, ax_relation_cache.cc,
  inspector_type_builder_helper.cc
- `third_party/blink/renderer/modules/broadcastchannel/`: broadcast_channel.cc
- `third_party/blink/renderer/modules/cache_storage/`: cache.cc, cache_storage.cc
- `third_party/blink/renderer/modules/canvas/canvas2d/`: base_rendering_context_2d.cc, canvas_gradient.cc,
  canvas_path.cc, canvas_pattern.cc, canvas_rendering_context_2d_state.cc
- `third_party/blink/renderer/modules/canvas/imagebitmap/`: image_bitmap_factories.cc
- `third_party/blink/renderer/modules/clipboard/`: clipboard_promise.cc
- `third_party/blink/renderer/modules/compression/`: compression_stream.cc, decompression_stream.cc
- `third_party/blink/renderer/modules/cookie_store/`: cookie_store.cc
- `third_party/blink/renderer/modules/credentialmanagement/`: json.cc, public_key_credential.cc
- `third_party/blink/renderer/modules/crypto/`: crypto.cc, crypto_key.cc, normalize_algorithm.cc
- `third_party/blink/renderer/modules/delegated_ink/`: ink.h
- `third_party/blink/renderer/modules/direct_sockets/`: socket.h
- `third_party/blink/renderer/modules/encoding/`: text_decoder.cc, text_encoder.cc
- `third_party/blink/renderer/modules/eventsource/`: event_source.cc
- `third_party/blink/renderer/modules/file_system_access/`: file_system_writable_file_stream.cc
- `third_party/blink/renderer/modules/indexeddb/`: indexed_db.h
- `third_party/blink/renderer/modules/locks/`: lock.cc, lock_manager.cc
- `third_party/blink/renderer/modules/ml/`: ml.cc
- `third_party/blink/renderer/modules/remote_objects/`: remote_object.cc
- `third_party/blink/renderer/modules/service_worker/`: service_worker.cc
- `third_party/blink/renderer/modules/storage/`: cached_storage_area.cc, storage_area.cc
- `third_party/blink/renderer/modules/webcodecs/`: video_encoder.cc
- `third_party/blink/renderer/modules/webgpu/`: gpu.cc
- `third_party/blink/renderer/platform/`: timer.cc
- `third_party/blink/renderer/platform/animation/`: timing_function.cc
- `third_party/blink/renderer/platform/bindings/`: parkable_string.cc, script_state.cc
- `third_party/blink/renderer/platform/exported/`: web_drag_data.cc
- `third_party/blink/renderer/platform/fonts/`: font_cache.cc, font_custom_platform_data.cc, font_description.cc,
  font_fallback_iterator.cc, font_fallback_list.cc, font_fallback_priority.h, font_height.cc, font_metrics.cc,
  font_orientation.cc, font_selection_algorithm.cc, font_selection_types.h, font_selector.cc,
  font_variant_alternates.cc, glyph.h, orientation_iterator.cc, palette_interpolation.cc, script_run_iterator.cc,
  simple_font_data.cc, small_caps_iterator.cc, symbols_iterator.cc, unicode_range_set.cc
- `third_party/blink/renderer/platform/fonts/linux/`: font_cache_linux.cc
- `third_party/blink/renderer/platform/fonts/mac/`: font_cache_mac.mm, font_matcher_mac.mm
- `third_party/blink/renderer/platform/fonts/opentype/`: color_table_lookup.cc, open_type_caps_support.cc,
  open_type_cpal_lookup.cc, open_type_vertical_data.cc
- `third_party/blink/renderer/platform/fonts/shaping/`: font_features.cc, han_kerning.cc, harfbuzz_face.cc,
  ng_shape_cache.h, run_segmenter.cc, shape_options.h, shape_result.cc, shape_result_bloberizer.cc,
  shape_result_run.h, shape_result_spacing.cc, shape_result_view.cc, shaping_line_breaker.cc, text_spacing_trim.h,
  variation_selector_mode.cc
- `third_party/blink/renderer/platform/fonts/skia/`: skia_text_metrics.cc
- `third_party/blink/renderer/platform/geometry/`: blend.h, contoured_rect.cc, float_polygon.cc,
  float_rounded_rect.cc, layout_unit.cc, math_functions.h, path.cc, path_builder.cc, physical_size.cc,
  stroke_data.cc
- `third_party/blink/renderer/platform/graphics/`: bitmap_image.cc, color.cc, generated_image.cc, gradient.cc,
  graphics_context.cc, image_orientation.cc, styled_stroke_data.cc
- `third_party/blink/renderer/platform/graphics/compositing/`: paint_artifact_compositor.cc,
  paint_chunks_to_cc_layer.cc, pending_layer.cc
- `third_party/blink/renderer/platform/graphics/filters/`: fe_lighting.cc, filter.cc, paint_filter_builder.cc
- `third_party/blink/renderer/platform/graphics/gpu/`: drawing_buffer.cc
- `third_party/blink/renderer/platform/graphics/paint/`: cull_rect.cc, geometry_mapper.cc, paint_chunker.cc,
  paint_shader.h
- `third_party/blink/renderer/platform/image-encoders/`: image_encoder.cc
- `third_party/blink/renderer/platform/loader/`: allowed_by_nosniff.cc, link_header.cc, subresource_integrity.cc
- `third_party/blink/renderer/platform/loader/cors/`: cors.cc
- `third_party/blink/renderer/platform/loader/fetch/`: render_blocking_behavior.h, resource_loader.cc
- `third_party/blink/renderer/platform/network/`: http_parsers.cc
- `third_party/blink/renderer/platform/network/mime/`: mime_type_registry.cc
- `third_party/blink/renderer/platform/scheduler/common/`: features.cc
- `third_party/blink/renderer/platform/scheduler/main_thread/`: main_thread_scheduler_impl.h
- `third_party/blink/renderer/platform/text/`: character.cc, character_property_data.h,
  character_property_data_generator.cc, character_variation_sequences.cc, date_components.cc, date_time_format.cc,
  east_asian_spacing_type.h, emoji_segmentation_category.h, han_kerning_char_type.h, hyphenation.cc,
  layout_locale.cc, writing_direction_mode.cc
- `third_party/blink/renderer/platform/transforms/`: affine_transform.cc, perspective_transform_operation.cc
- `third_party/blink/renderer/platform/weborigin/`: kurl.cc, security_origin.cc
- `third_party/blink/renderer/platform/wtf/`: uuid.cc, wtf.cc
- `third_party/blink/renderer/platform/wtf/text/`: case_map.cc, format.cc, math_transform.cc, string_buffer.h,
  string_builder.cc, string_view.cc, text_codec_cjk.cc, utf16.h, utf8.h
- `ui/gfx/`: color_conversions.cc
- `ui/gfx/geometry/`: cubic_bezier.cc, matrix44.cc, quaternion.cc, rect.h, size.h, transform_util.cc
- `ui/native_theme/`: native_theme_base.cc
- `ui/views/`: view.h
