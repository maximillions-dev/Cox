// Optional UI tests. Install Playwright and Chromium outside the compiler.
const {chromium} = require('playwright');
const assert = require('node:assert/strict');
const path = require('node:path');
const {pathToFileURL} = require('node:url');
const file = pathToFileURL(path.resolve(__dirname, '../playground.html')).href;

async function main() {
    const browser = await chromium.launch({executablePath:process.env.CHROMIUM || undefined});
    try {
        for (const width of [360, 412, 768, 840, 1280]) {
            const page = await browser.newPage({viewport:{width,height:812},offline:true});
            const errors = [];
            page.on('pageerror', e => errors.push(e.message));
            page.on('request', req => {
                if (/^https?:/.test(req.url())) errors.push(req.url());
            });
            await page.goto(file);
            const finished = () => page.waitForSelector('#status.ok, #status.error', {timeout:10000});
            const run = async () => { await page.click('#run'); await finished() };
            await finished();
            const narrow = width<=550 || (width>800 && width<=960);
            assert.match(await page.textContent('#out'),narrow?/42 seconds/:/14m 1s/);
            assert.ok(await page.evaluate(() => document.body.scrollWidth<=innerWidth &&
                document.getElementById('code').scrollWidth<=document.getElementById('code').clientWidth));
            const toolbar = page.locator('.output .bar');
            assert.ok(await toolbar.evaluate(el => el.scrollWidth <= el.clientWidth),
                      'Compiler actions must fit at '+width+' px');
            if (width===1280 && process.env.COX_SCREENSHOT)
                await page.screenshot({path:process.env.COX_SCREENSHOT});
            if (width===1280 || width===360) {
                const count = await page.locator('#sample option').count();
                for (let i=0; i<count; i++) {
                    await page.selectOption('#sample',String(i));
                    await run();
                    assert.equal(await page.textContent('#status'),'Exit 0',await page.textContent('#err'));
                    assert.ok((await page.textContent('#out')).length>0);
                }
                await page.selectOption('#sample',{label:'count.cox'});
                await page.fill('#stdin','Kick snare KICK');
                await run();
                assert.equal(await page.textContent('#out'),'kick\t2\nsnare\t1\n');
                await page.selectOption('#sample',{label:'plays.cox'});
                const colored = async cls => page.locator('#paint .'+cls).allTextContents();
                assert.ok((await colored('type')).includes('map'));
                assert.ok((await colored('type')).includes('float'));
                assert.ok((await colored('type')).includes('lists'));
                await page.fill('#code','fn main() { for i in 0..2 { println(1_2.5E-1) } }');
                await run();
                assert.deepEqual(await colored('num'),['0','2','1_2.5E-1']);
                assert.equal(await page.textContent('#out'),'1.25\n1.25\n');
                await page.selectOption('#sample',{label:'tempo.cox'});
                await page.click('[data-action="exports"]');
                await finished();
                const api = JSON.parse(await page.textContent('#out'));
                assert.deepEqual(api.functions.map(f => f.name),['adjust','tap','delays']);
                assert.equal(await page.textContent('#command'),'cox exports tempo.cox');
                await page.selectOption('#sample','1');
                for (const [action, selector, pattern] of [['test','#out',/1 test passed/],
                                                            ['check','#hint',/passed/],
                                                            ['ir','#out',/main\/0/]]) {
                    await page.click('[data-action="'+action+'"]');
                    await finished();
                    assert.match(await page.textContent(selector),pattern);
                }
                await page.fill('#code','fn main() {\n    pritnln("Cox")\n}');
                await run();
                assert.match(await page.textContent('#err'),/Did you mean 'println'/);
                await page.click('#jump');
                assert.equal(await page.evaluate(()=>document.getElementById('code').selectionStart),12);
                await page.fill('#code','fn main(){while true {}}');
                await page.click('#run');
                await page.keyboard.press('Escape');
                assert.equal(await page.textContent('#status'),'Stopped');
                await page.fill('#code','fn main(){println(args()[0])}');
                await page.fill('#args','"São Paulo"');
                await page.keyboard.press('Control+Enter');
                await finished();
                assert.equal(await page.textContent('#out'),'São Paulo\n');
                const download = page.waitForEvent('download');
                await page.click('#save');
                assert.equal((await download).suggestedFilename(),'events.cox');
                await page.selectOption('#sample','0');
                await page.selectOption('#sample','1');
                assert.match(await page.inputValue('#code'),/args\(\)/);
                page.once('dialog',dialog=>dialog.accept());
                await page.click('#reset');
                assert.match(await page.inputValue('#code'),/enum Event/);
                await page.setInputFiles('#file',{name:'local.cox',mimeType:'text/plain',
                    buffer:Buffer.from('fn main(){println("</script><b>safe</b>")}')});
                await page.waitForFunction(()=>document.getElementById('code').value.includes('safe'));
                assert.equal(await page.textContent('#status'),'Ready');
                await run();
                assert.equal(await page.textContent('#out'),'</script><b>safe</b>\n');
                assert.equal(await page.locator('#out b, #paint b').count(),0);
            }
            assert.deepEqual(errors,[]);
            console.log('Offline playground passed at '+width+'px');
            await page.close();
        }
    } finally {
        await browser.close();
    }
}
main().catch(error=>{ console.error(error); process.exitCode=1 });
