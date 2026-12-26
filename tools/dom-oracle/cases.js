// Scripts whose answers in Chromium the tests of app/dom_tests.blood compare with.
// Documents that scripts make, and the internals of custom elements.
const DOCUMENTS = [
  "new DOMParser().parseFromString('<p id=a>Hi<b>x','text/html').body.innerHTML",
  "D=new DOMParser().parseFromString('<title>T  t</title><p id=a class=k>Hi','text/html');[D.title,D.contentType,D.compatMode,D.defaultView,D.readyState,D.nodeType,D.querySelector('#a').textContent,D.getElementById('a').ownerDocument===D,D.getElementsByClassName('k').length,D!==document,D.documentElement.isConnected,D instanceof Document,D.nodeName]",
  "[document.compatMode,document.title,document.body.children.length]",
  "X=new DOMParser().parseFromString('<svg xmlns=\"http://www.w3.org/2000/svg\"><g a=\"1&amp;2\"/></svg>','image/svg+xml');[X.documentElement.outerHTML,X.documentElement.namespaceURI,X.contentType,X.documentElement.firstChild.getAttribute('a')]",
  "X=new DOMParser().parseFromString('<?xml version=\"1.0\"?><!DOCTYPE r><!--c--><r><Item k=\"v\">a&#65;&#x42;<![CDATA[<c>]]></Item><Item/></r>','text/xml');[X.documentElement.tagName,X.getElementsByTagName('Item').length,X.querySelector('Item').textContent,X.childNodes.length,X.documentElement.namespaceURI,X.querySelector('Item').getAttribute('k'),X.doctype.name]",
  "E=new DOMParser().parseFromString('<a><b></a>','text/xml');[E.querySelector('parsererror')!==null,E.documentElement.tagName]",
  "E=new DOMParser().parseFromString('','text/xml');[E.querySelector('parsererror')!==null,E.documentElement.tagName]",
  "new XMLSerializer().serializeToString(new DOMParser().parseFromString('<p>a<br>b&nbsp;c<img src=x alt=\"<\">','text/html'))",
  "try{new DOMParser().parseFromString('x','nope')}catch(e){e.message}",
  "H=document.implementation.createHTMLDocument('Hey');[H.title,H.documentElement.outerHTML,document.implementation===document.implementation]",
  "H=document.implementation.createHTMLDocument();H.body.innerHTML='<img src=x onerror=boom()><p>q';[H.documentElement.outerHTML,H.images.length]",
  "b=H.body;b.firstChild;[b.ownerDocument===H,b.isConnected,b.firstChild.ownerDocument===H,H.ownerDocument,H.isConnected,H.contains(b),document.createElement('i').ownerDocument===document,document.createElement('i').isConnected]",
  "e=H.querySelector('p');document.body.append(document.adoptNode(e));[e.ownerDocument===document,e.isConnected,H.querySelector('p')]",
  "n=H.querySelector('img');document.body.append(n);[n.ownerDocument===document,n.isConnected,H.images.length];",
  "n.remove();e.remove();C=document.implementation.createDocument('http://www.w3.org/2000/svg','svg',null);[C.documentElement.tagName,C.contentType,new XMLSerializer().serializeToString(C)]",
  "try{H.append(document.createElement('div'))}catch(e){e.name}",
  "class A extends HTMLElement{static formAssociated=true;constructor(){super();this.i=this.attachInternals();this.i.role='button';this.attachShadow({mode:'closed'})}};customElements.define('x-a',A);document.head.insertAdjacentHTML('beforeend','<style>x-a:state(on){color:rgb(1,2,3)}</style>');document.body.insertAdjacentHTML('beforeend','<form id=f><x-a id=a name=n></x-a><input name=t value=1></form>');a=document.getElementById('a');[a.i.role,a.i.form===f,a.i.shadowRoot!==null,a.shadowRoot,a.i.willValidate,a.i.validity.valid,a.i.checkValidity(),Object.prototype.toString.call(a.i)]",
  "[getComputedStyle(a).color,(a.i.states.add('on'),getComputedStyle(a).color),a.matches(':state(on)'),a.i.states.size,[...a.i.states],(a.i.states.delete('on'),getComputedStyle(a).color)]",
  "a.i.setFormValue('v');[...new FormData(f)]","a.i.setFormValue(null);[...new FormData(f)]","F=new FormData;F.append('p','1');F.append('q','2');a.i.setFormValue(F);F.append('r','3');[...new FormData(f)]",
  "a.i.setValidity({customError:true},'bad');c=0;a.addEventListener('invalid',()=>c++);[a.i.validity.valid,a.i.validity.customError,a.i.validationMessage,a.i.checkValidity(),c]",
  "try{a.i.setValidity({customError:true})}catch(e){e.name+e.message}","try{a.attachInternals()}catch(e){e.name+e.message}","try{document.body.attachInternals()}catch(e){e.name+e.message}",
  "customElements.define('x-b',class extends HTMLElement{constructor(){super();this.i=this.attachInternals()}});b=document.createElement('x-b');try{b.i.setFormValue('')}catch(e){e.name+e.message}","try{b.i.form}catch(e){e.name+e.message}","[b.i.role,b.i.ariaLabel,b.i.states.size]","try{new ElementInternals}catch(e){e.message}",
  "document.head.insertAdjacentHTML('beforeend','<style>x-c:not(:defined){opacity:0.5}</style>');document.body.insertAdjacentHTML('beforeend','<x-c id=cc></x-c>');q=getComputedStyle(cc).opacity;customElements.define('x-c',class extends HTMLElement{});[q,getComputedStyle(cc).opacity]",
  "H=null;D=null;X=null;1",
];
module.exports = { DOCUMENTS };
