// Pages, what happens to them, and what to watch. `t` moves every animation on by so many ms. The
// others are attributes to set, as [id, attribute, value]. `watch` lists [id, properties].
module.exports = [
  { html: '<style>#a{color:rgb(0,0,0);width:100px;transition:all 1s linear}#a.x{color:rgb(200,100,0);width:200px;opacity:0}</style><div id=a>x</div>',
    watch: [['a', 'color width opacity']], steps: [0, ['a', 'class', 'x'], 0, 250, 500, 250, 10] },
  { html: '<style>#a{width:100px;height:20px;margin-left:0px;transition:width 1s linear .5s,height 2s steps(4),margin 400ms ease-in}#a.x{width:200px;height:100px;margin:40px}</style><div id=a></div>',
    watch: [['a', 'width height margin-left margin-top']], steps: [['a', 'class', 'x'], 200, 200, 300, 600, 600, 300] },
  // Reversed on the way, twice.
  { html: '<style>#a{width:100px;transition:width 1s linear}#a.x{width:200px}</style><div id=a></div>',
    watch: [['a', 'width']], steps: [['a', 'class', 'x'], 400, ['a', 'class', ''], 0, 100, ['a', 'class', 'x'], 100, 300, 300] },
  // To a third value on the way.
  { html: '<style>#a{width:100px;transition:width 1s linear}</style><div id=a style="width:100px"></div>',
    watch: [['a', 'width']], steps: [['a', 'style', 'width:200px'], 500, ['a', 'style', 'width:0px'], 0, 500, 500] },
  // Not listed any more, and no duration any more.
  { html: '<style>#a{width:100px;height:1px;transition:width 1s linear,height 1s linear}#a.x{width:200px;height:101px}#a.y{transition:height 1s linear}#a.z{transition:none}</style><div id=a></div>',
    watch: [['a', 'width height']], steps: [['a', 'class', 'x'], 500, ['a', 'class', 'x y'], 0, 100, ['a', 'class', 'x z'], 0] },
  // Inherited values.
  { html: '<style>*{transition:color 1s linear}</style><div id=a style="color:rgb(0,0,0)">x<p id=b>y<i id=c>z</i></p></div>',
    watch: [['a', 'color'], ['b', 'color'], ['c', 'color']], steps: [['a', 'style', 'color:rgb(200,0,0)'], 100, 100, 700, 100, 100, 100] },
  // One that inherits a color in transition starts with it only where the change is about both.
  { html: '<style>.t{transition:color 1s linear}.on *{opacity:.9}.on .g{color:rgb(200,0,0)}</style><div id=r><div id=a class="t g"><p id=b><i id=c class=t>x</i></p></div></div>',
    watch: [['a', 'color'], ['b', 'color'], ['c', 'color']], steps: [['r', 'class', 'on'], 200, 300, 100, 200, 200, 200, 200] },
  { html: '<style>.t{transition:color 1s linear}.on .g{color:rgb(200,0,0)}</style><div id=r><div id=a class="t g"><p id=b><i id=c class=t>x</i></p></div></div>',
    watch: [['a', 'color'], ['b', 'color'], ['c', 'color']], steps: [['r', 'class', 'on'], 200, 300, 100, 200, 200, 200, 200] },
  // The inner one changes alone while the color moves.
  { html: '<style>.t{transition:color 1s linear}</style><div id=a class=t style="color:rgb(0,0,0)"><p id=b><i id=c class=t>x</i></p></div>',
    watch: [['a', 'color'], ['b', 'color'], ['c', 'color']], steps: [['a', 'style', 'color:rgb(200,0,0)'], ['c', 'style', 'opacity:.5'], 200, ['c', 'style', 'opacity:.4'], 300, 100, 200, 200, 200, 200] },
  { html: '<style>.t{transition:color 1s linear}</style><div id=a class=t style="color:rgb(0,0,0)"><p id=b><i id=c class=t>x</i></p></div>',
    watch: [['a', 'color'], ['b', 'color'], ['c', 'color']], steps: [['a', 'style', 'color:rgb(200,0,0)'], 200, ['c', 'style', 'opacity:.4'], 300, ['c', 'style', 'opacity:.3'], 100, 200] },
  { html: '<style>#a{font-size:10px;transition:font-size 1s linear}#b{width:2em;letter-spacing:.1em}</style><div id=a><p id=b>y</p></div>',
    watch: [['a', 'font-size'], ['b', 'font-size width letter-spacing margin-top']], steps: [['a', 'style', 'font-size:20px'], 300, 300, 400] },
  // currentcolor, and a border that follows the color.
  { html: '<style>#a{color:rgb(0,0,0);border:1px solid;background-color:rgb(0,0,0);transition:background-color 1s linear}#a.x{color:rgb(100,0,0);background-color:currentcolor}</style><div id=a></div>',
    watch: [['a', 'color border-top-color background-color']], steps: [['a', 'class', 'x'], 500, 500] },
  // Discrete values.
  { html: '<style>#a{text-align:left;float:left;visibility:hidden;transition:all 1s linear}#a.x{text-align:right;float:none;visibility:visible}#a.y{transition-behavior:allow-discrete}</style><div id=a class=y></div><div id=b></div>',
    watch: [['a', 'text-align float visibility']], steps: [['a', 'class', 'x y'], 100, 500, 500, ['a', 'class', ''], 100, 900] },
  { html: '<style>#a{display:block;opacity:1;transition:opacity 1s linear,display 1s allow-discrete}#a.x{display:none;opacity:0}</style><div id=a></div>',
    watch: [['a', 'display opacity']], steps: [['a', 'class', 'x'], 500, 600, ['a', 'class', ''], 0, 100] },
  // The parts of `transition` that repeat.
  { html: '<style>#a{width:0px;height:0px;padding-left:0px;transition-property:width,height,padding-left;transition-duration:1s,2s;transition-timing-function:linear}#a.x{width:100px;height:100px;padding-left:100px}</style><div id=a></div>',
    watch: [['a', 'width height padding-left']], steps: [['a', 'class', 'x'], 500, 500, 500] },
  // Generated boxes.
  { html: '<style>#a::before{content:"x";color:rgb(0,0,0);transition:color 1s linear}#a.x::before{color:rgb(100,0,0)}#a::after{content:"y";animation:k 1s linear infinite}@keyframes k{to{opacity:0}}</style><div id=a></div>',
    watch: [['a::before', 'color'], ['a::after', 'opacity']], steps: [['a', 'class', 'x'], 300, 300, 600] },

  { html: '<style>@keyframes k{from{width:0px;color:rgb(0,0,0)}50%{width:300px}to{width:100px;color:rgb(200,0,0)}}#a{animation:k 1s}#b{animation:k 1s linear 2 alternate both}#c{animation:k 1s linear -.25s reverse forwards}</style><div id=a>x</div><div id=b>y</div><div id=c>z</div>',
    watch: [['a', 'width color'], ['b', 'width color'], ['c', 'width color']], steps: [0, 100, 400, 300, 200, 500, 700] },
  // A curve for one key, values that are left out, and one that stands alone.
  { html: '<style>@keyframes k{0%{left:10px;animation-timing-function:steps(2)}40%{left:110px;top:5px}100%{height:50px}}#a{position:relative;left:50px;top:25px;height:10px;animation:k 1s cubic-bezier(.4,0,.2,1) 200ms both}</style><div id=a></div>',
    watch: [['a', 'left top height']], steps: [0, 100, 200, 200, 300, 300, 500] },
  // Later names win, and the same name can run twice.
  { html: '<style>@keyframes k{to{opacity:0;width:0px}}@keyframes l{to{opacity:.5}}#a{width:100px;animation:k 1s linear,l 2s linear,k 4s linear}#a.x{animation-name:l,k}#a.y{animation:none}</style><div id=a></div>',
    watch: [['a', 'opacity width']], steps: [500, 700, ['a', 'class', 'x'], 0, 100, ['a', 'class', 'y'], 0] },
  // Against the cascade.
  { html: '<style>@keyframes k{to{width:200px;height:200px}}#a{width:100px!important;height:100px;animation:k 1s linear forwards;transition:height 1s linear}</style><div id=a style="height:0px"></div>',
    watch: [['a', 'width height']], steps: [500, ['a', 'style', 'height:50px'], 0, 250, 300] },
  // Units, variables, keywords for all properties, and rules that change.
  { html: '<style>:root{--w:40px}@keyframes k{from{width:1em;color:inherit;height:var(--w);margin-left:initial}to{width:10vw;color:rgb(0,0,100);height:calc(var(--w)*2);margin-left:20px}}#p{color:rgb(100,0,0)}#a{font-size:20px;margin-left:5px;animation:k 1s linear infinite}</style><div id=p><div id=a>x</div></div>',
    watch: [['a', 'width color height margin-left']], steps: [0, 500, 250, 500] },
  { html: '<style>@keyframes k{from{font-size:10px;width:1em}to{font-size:200%;width:2em}}#a{font-size:20px;animation:k 1s linear}</style><div id=a>x<p id=b>y</p></div>',
    watch: [['a', 'font-size width'], ['b', 'font-size margin-top']], steps: [0, 500, 400, 200] },
  { html: '<style>@keyframes k{to{--c:rgb(1,2,3)}}#a{--c:rgb(4,5,6);color:var(--c);animation:k 1s linear}</style><div id=a>x<p id=b style="background-color:var(--c)">y</p></div>',
    watch: [['a', 'color'], ['b', 'background-color']], steps: [0, 400, 200, 500] },
  { html: '<style>@media (min-width:1px){@keyframes k{to{width:200px}}}@media print{@keyframes k{to{width:300px}}}@keyframes "l"{to{width:400px}}#a,#b{width:0px;animation:k 1s linear}#b{animation-name:l}</style><div id=a></div><div id=b></div>',
    watch: [['a', 'width'], ['b', 'width']], steps: [500] },
  // Sums.
  { html: '<style>@keyframes k{from{margin-left:10px}to{margin-left:30px}}#a{margin-left:100px;animation:k 1s linear;animation-composition:add}@keyframes l{to{translate:10px 20px;filter:blur(10px)}}#b{translate:5px;filter:blur(4px);animation:l 1s linear;animation-composition:accumulate}</style><div id=a></div><div id=b></div>',
    watch: [['a', 'margin-left'], ['b', 'translate']], steps: [0, 500, 400] },
  // Times without a duration, and odd counts.
  { html: '<style>@keyframes k{from{width:10px}to{width:20px}}div{width:0px}#a{animation:k 0s both}#b{animation:k 1s linear 0 both}#c{animation:k 1s linear 2.5 forwards}#d{animation:k 1s linear .5 alternate-reverse both}</style><div id=a></div><div id=b></div><div id=c></div><div id=d></div>',
    watch: [['a', 'width'], ['b', 'width'], ['c', 'width'], ['d', 'width']], steps: [0, 250, 1000, 2000] },
  // Shown again, an animation starts over.
  { html: '<style>@keyframes k{to{width:200px}}#a{width:100px;animation:k 1s linear}</style><section id=p><div id=a></div></section>',
    watch: [['a', 'width']], steps: [500, ['p', 'style', 'display:none'], ['p', 'style', ''], 0, 250] },
  { html: '<style>@keyframes k{from{transform:none}to{transform:translateX(100px) rotate(90deg)}}#a{width:100px;height:100px;animation:k 1s linear}#b{width:50px;height:50px;transition:transform 1s linear;transform:translate(-50%,-50%)}#b.x{transform:translate(-50%,-50%) scale(2)}</style><div id=a></div><div id=b></div>',
    watch: [['a', 'transform'], ['b', 'transform']], steps: [0, 250, ['b', 'class', 'x'], 500, 300] },
];
