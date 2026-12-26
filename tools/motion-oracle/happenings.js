// Pages, what happens to them, and for how long to wait after it. The events that Chromium sends in
// each wait are the answer. A step is [id, attribute, value, ms], or a number of ms. The attribute
// `-` takes the element out, `?` sets a class and asks for a style before the next frame.
// Real time passes, so nothing may be due within 40 ms of the end of a wait.
module.exports = [
  { html: '<style>#a{width:0px;height:0px;opacity:1;transition:width 100ms,height 200ms 150ms,opacity 300ms -200ms}#a.x{width:9px;height:9px;opacity:0}</style><div id=a></div>',
    steps: [['a', 'class', 'x', 60], 200, 200] },
  // Shorthands.
  { html: '<style>#a{transition:margin 100ms,border-color 100ms}#a.x{margin:1px;border-color:red}</style><div id=a></div>', steps: [['a', 'class', 'x', 200]] },
  // Back again on the way, to a third value, and back when over.
  { html: '<style>#a{width:0px;transition:width 400ms linear}</style><div id=a></div>',
    steps: [['a', 'style', 'width:100px', 200], ['a', 'style', '', 100], ['a', 'style', 'width:50px', 600], ['a', 'style', '', 600]] },
  // Four ways to stop a transition.
  { html: '<style>#a{width:0px;transition:width 400ms linear}#a.x{width:9px}#a.y{transition:none}#a.z{display:none}</style><div id=a></div>',
    steps: [['a', 'class', 'x', 200], ['a', 'class', 'x y', 100], ['a', 'class', '', 500], ['a', 'class', 'x', 200], ['a', 'class', 'x z', 100], ['a', 'class', '', 100], ['a', 'class', 'x', 200], ['a', '-', '', 100]] },
  // A wait is no start.
  { html: '<style>#a{width:0px;transition:width 400ms linear 200ms}#a.x{width:9px}#a.y{transition:none}</style><div id=a></div>',
    steps: [['a', 'class', 'x', 100], ['a', 'class', 'x y', 100]] },
  // Begun and ended between two frames.
  { html: '<style>#a{width:0px;transition:width 200ms linear}#a.x{width:9px}</style><div id=a></div>', steps: [['a', '?', 'x', 0], ['a', '?', '', 300]] },
  { html: '<style>#a{width:0px;transition:width 200ms linear}#a.x{width:9px}</style><div id=a></div>', steps: [['a', 'class', 'x', 0], ['a', 'class', '', 300]] },
  // Animations.
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 200ms 100ms 3}</style><div id=a></div>', steps: [['a', 'class', 'x', 50], 150, 200, 200, 200] },
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 200ms -300ms 3 alternate forwards}</style><div id=a></div>', steps: [['a', 'class', 'x', 50], 100, 200, ['a', 'class', '', 100]] },
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 0s,k 1s 0,k 100ms -200ms}</style><div id=a></div>', steps: [['a', 'class', 'x', 100]] },
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 200ms infinite}#a.y{animation:none}</style><div id=a></div>', steps: [['a', 'class', 'x', 100], 200, 200, ['a', 'class', 'x y', 100]] },
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 400ms}#a.y{animation-play-state:paused}#a.z{display:none}</style><div id=a></div>',
    steps: [['a', 'class', 'x y', 100], ['a', 'class', 'x', 200], ['a', 'class', 'x y', 400], ['a', 'class', 'x', 100], ['a', 'class', 'x z', 100], ['a', 'class', 'x', 100], ['a', '-', '', 100]] },
  // Never started for it waits, and gone.
  { html: '<style>@keyframes k{to{width:9px}}#a.x{animation:k 400ms 300ms}</style><div id=a></div>', steps: [['a', 'class', 'x', 100], ['a', 'class', '', 100]] },
  // Several names, and generated boxes.
  { html: '<style>@keyframes k{to{width:9px}}@keyframes l{to{height:9px}}#a.x{animation:l 100ms,k 100ms}#a.y{animation:k 300ms,l 300ms}</style><div id=a></div>', steps: [['a', 'class', 'x', 200], ['a', 'class', 'y', 100], ['a', 'class', '', 100]] },
  { html: '<style>@keyframes k{to{width:9px}}#a::before{content:"x"}#a::after{content:"y";color:rgb(0,0,0);transition:color 100ms}#a.x::before{animation:k 100ms}#a.x::after{color:rgb(9,9,9)}#a.y::before{content:none}</style><div id=a></div>',
    steps: [['a', 'class', 'x', 200], ['a', 'class', '', 200], ['a', 'class', 'x', 50], ['a', 'class', 'x y', 100]] },
  // Times that sum up: an end delay is none, and more than one element.
  { html: '<style>@keyframes k{to{width:9px}}.x p{animation:k 100ms;opacity:0}p{transition:opacity 100ms}</style><div id=a><p id=b>1</p><p id=c>2</p></div>', steps: [['a', 'class', 'x', 200]] },
];
