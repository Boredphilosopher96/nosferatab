// XPath expressions, and scripts that use the interfaces around them, for generate.js. Left out are
// unordered results that Chromium gives in another order than that of the document.
const XPATH_PAGE = `<!doctype html><html lang=en><head><title>T</title></head><body><!--note--><div id=a class="k one" data-n=5><p>first <b>bold</b> tail</p><p id=p2 title="x y">second</p><span>3</span><span>10</span><ul><li>a</li><li class=k>b</li><li>c<ul><li>d</li><li>e</li></ul></li></ul></div><div id=b><input type=text value=v><svg><g id=g><path/></g></svg><button disabled>Send   now</button><b xml:lang="en-US"><i>deep</i></b></div><p>last</p></body></html>`;
const EXPRESSIONS = [
  "//b", "//li", "//li[1]", "(//li)[1]", "//li[last()]", "(//li)[last()]", "//li[position()<3]", "//ul/li[2]/text()", "//*[@id='a']/p[2]/@title", "//@id",
  "//div/@*", "//p[contains(.,'bold')]", "//p[contains(text(),'first')]", "//button[normalize-space()='Send now']", "//div[@class='k one']", "//*[@class]",
  "//li[@class='k']/following-sibling::li", "//li[@class='k']/preceding-sibling::*", "//i/ancestor-or-self::*[1]", "//i/ancestor::*[1]", "//i/ancestor::div",
  "//b/..", "//ul[1]", "//p[2]", "/html/body/div[2]/input", "/", "/*", "//comment()", "//text()[normalize-space()]", "//body/node()", "//p/following::*",
  "//p/preceding::*[1]", "(//p/preceding::*)[1]", "//b/following::text()[1]", "//span[. > 5]", "//span[. = 3]", "//span[number(.)>=3 and .<10]",
  "//div[count(p)=2]", "//div[p]", "//div[not(p)]", "//*[self::p or self::b]", "//DIV", "//Div[@ID='a']", "//svg", "//*[local-name()='svg']",
  "//*[name()='path']", "//*[local-name()='g']/*", "//path", "id('a b')", "id('p2')/following-sibling::*[1]", "//nope", "descendant::li[3]", "//ul//li[2]",
  "//ul//ul/li", "//div//b[1]", "//*[@disabled]", "//li[ul]", "//li[not(ul)][2]", "//li[2][@class]", "//li[@class][1]", "//b[lang('en')]", "//i[lang('EN')]",
  "//*[starts-with(@id,'p')]", "//span[2]/preceding-sibling::span[1]", "//li[position()=last()-1]", "//li[position() mod 2 = 1]", "/descendant::li[2]",
  "//div[2]//*", "//*[text()='bold']", "//*[.='bold']", "//html", "./html/body/div", "html", "child::html/child::body", "//div[@data-n > 4]",
  "//div[@data-n='5']/@data-n", "self::node()", "//li/text()[.='c']/..", "//ul/li[3]/ul/li[1]/ancestor::li", "//ul/li[3]/ul/li[1]/ancestor::ul[2]", "//title",
  "//head/following-sibling::*", "//div[1]/*[2]", "//input[@type='text' and @value='v']", "//a|//b", "1+2*3", "10 div 4", "7 mod 3", "-7 mod 3", "-(3)", "- - 3",
  "2 - 1", "1 = 1", "1 = '1'", "'a' = 'b'", "1 != 2", "true() = 1", "1 div 0", "-1 div 0", "0 div 0", "1 < 2", "'3' > 2", "//span = 10", "//span != 10",
  "//span < 4", "5 > //span", "//span = //li", "//span = true()", "//nope = false()", "string(//p)", "string(1.50)", "string(1e3)",
  "string(100000000000000000000000)", "string(0.0000001)", "string(-0)", "string(true())", "concat('a','b',1)", "substring('12345',2,3)",
  "substring('12345',1.5,2.6)", "substring('12345',0,3)", "substring('12345',0 div 0,3)", "substring('12345',-42,1 div 0)", "substring('12345',2)",
  "substring-before('1999/04','/')", "substring-after('1999/04','/')", "string-length('abc')", "string-length(//p)", "normalize-space('  a  b ')",
  "translate('bar','abc','AB')", "translate('--aa--','-','')", "count(//li)", "sum(//span)", "floor(2.6)", "ceiling(2.2)", "round(2.5)", "round(-2.5)",
  "round(1.4999)", "number('  12 ')", "number('1e3')", "number('-1.5')", "number('- 1')", "number('')", "number(//span)", "number(true())", "boolean('')",
  "boolean('0')", "boolean(0)", "boolean(//nope)", "not(//b)", "local-name(//b)", "name(//@id)", "namespace-uri(//b)", "namespace-uri(//*[local-name()='g'])",
  "local-name(//comment())", "contains('abc','')", "starts-with('abc','ab')", "//li[1] = 'a' or false()", "last()", "position()", "lang('en')", "'it''s'",
  "\"it's\"", "string(.)", ".5", "", "//", "//[", "///b", "b[", "b]", "foo()", "count()", "count(1,2)", "count('a')", "//b/", "1 +", "'open", "$x", "x:b", "x:*",
  "child::", "bogus::b", "//b[@]", "//b[1", "/ /", "//b | 1", "1 | 2", "..", "@id", "and", "div", "div div div", "* * *", "//b//", "p[position()]", "//*[1]/*[1]",
  "not(1)", "//p[true()]", "//p[0]", "//p['a']", "//p['']", "//li[(1)]", "//li[1+1]", "//li[count(//span)]", "//li[string-length('a')]", "//li[number('2')]",
  "//li[../@id]", "//b[ancestor::div[@id='a']]", "//*[@*]", "//*[namespace-uri()='http://www.w3.org/2000/svg']", "processing-instruction('a')",
  "//node()[self::li]", "//li[text()]", "//li[.//li]", "//div[.//button]//b"
];
// Says what an expression gives. Runs in the page.
const SAY = x=>{const d=n=>n===null?null:n instanceof Attr?'@'+n.name+'='+n.value:n.nodeType===1?n.localName+(n.id?'#'+n.id:'')+':'+n.textContent.slice(0,8):n.nodeName+':'+(n.nodeValue||'').slice(0,8);try{const r=document.evaluate(x,document,null,0,null);if(r.resultType===4){const o=[];let n;while(n=r.iterateNext())o.push(d(n));return o}return [r.resultType,String(r.resultType===1?r.numberValue:r.resultType===2?r.stringValue:r.booleanValue)]}catch(e){return e.name+': '+e.message}};
const SCRIPTS = [
  "document.evaluate('//li',document,null,7,null).snapshotLength","r=document.evaluate('//li',document,null,7);[r.snapshotItem(1).textContent,r.snapshotItem(99),r.resultType,r.invalidIteratorState]",
  "document.evaluate('.//b',document.getElementById('b'),null,9,null).singleNodeValue.tagName","document.evaluate('//nope',document,null,9,null).singleNodeValue",
  ...["document.evaluate('1',document,null,7)","document.evaluate('//b',document,null,7).numberValue","document.evaluate('//b',document,null,7).stringValue","document.evaluate('//b',document,null,7).booleanValue","document.evaluate('//b',document,null,7).singleNodeValue","document.evaluate('//b',document,null,7).iterateNext()","document.evaluate('//b',document,null,5).snapshotLength","document.evaluate('//b',document,null,5).snapshotItem(0)","document.evaluate('//b')","document.evaluate('//b',{})","document.evaluate('//b',document,null,33)","new XPathResult","new XPathExpression","document.evaluate('x:b',document,p=>'http://www.w3.org/1999/xhtml',7).snapshotLength","document.evaluate('x:g',document,p=>null)","document.evaluate('//x:g',document,p=>'http://www.w3.org/2000/svg',7).snapshotLength"].map(s=>`try{${s}}catch(e){e.name+': '+e.message}`),
  "r=document.evaluate('//li',document,null,4);r.iterateNext();document.body.append('z');try{r.iterateNext()}catch(e){[e.name,e.message,r.invalidIteratorState]}",
  "x=document.createExpression('count(li)');x.evaluate(document.querySelector('ul'),1).numberValue","x=new XPathEvaluator;x.evaluate('//b',document,null,7).snapshotLength","document.evaluate('//b',document,null,2).stringValue","document.evaluate('//b',document,null,1).numberValue","document.evaluate('//b',document,null,3).booleanValue",
  "[XPathResult.ORDERED_NODE_SNAPSHOT_TYPE,XPathResult.prototype.ANY_TYPE,String(document.evaluate('1',document))]",
  "n=document.createElement('div');n.innerHTML='<b>q</b>';document.evaluate('//b',n,null,7).snapshotLength","document.evaluate('ancestor::*',n.firstChild,null,7).snapshotLength","document.evaluate('/b',n,null,7).snapshotLength",
];
const XPATH = [`globalThis.say = ${SAY}; 0`, ...EXPRESSIONS.map(x => `say(${JSON.stringify(x)})`), ...SCRIPTS, 'delete globalThis.say; r = x = n = null; 1'];
module.exports = { XPATH_PAGE, XPATH };
