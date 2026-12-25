const sides = ['top', 'right', 'bottom', 'left'];
module.exports = ['display', 'position', 'float', 'clear', 'box-sizing', 'overflow-x', 'overflow-y', 'width', 'height', 'min-width', 'min-height',
  'max-width', 'max-height', 'vertical-align', ...sides.flatMap(s => ['margin-' + s, 'padding-' + s, 'border-' + s + '-width', 'border-' + s + '-style', 'border-' + s + '-color']),
  'left', 'border-top-left-radius', 'border-top-right-radius', 'flex-direction', 'flex-wrap', 'flex-grow', 'flex-shrink', 'flex-basis', 'order', 'align-items', 'align-self',
  'justify-content', 'row-gap', 'column-gap', 'font-family', 'font-size', 'font-weight', 'font-style', 'color', 'line-height', 'text-align', 'white-space-collapse', 'text-wrap-mode',
  'letter-spacing', 'word-spacing', 'text-indent', 'direction', 'visibility', 'text-transform', 'tab-size', 'background-color', 'opacity', 'z-index',
  'text-decoration-line', 'text-decoration-style', 'outline-style', 'outline-width'];
