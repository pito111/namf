// Run with Node.js after a nam_home build. Exercise the JS in the actual
// firmware image with a minimal form stub, without a browser or broker.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');
const image = fs.readFileSync(process.argv[2] || 'builds/ESP8266/latest_home.bin');
const start = image.indexOf('function tab(evt, tabName)');
assert.ok(start >= 0, 'Missing config script');
const script = new vm.Script(image.toString('utf8', start, image.indexOf(0, start)));

function panel(saved) {
    const form = new EventTarget();
    let focused, tab;
    const elements = {};
    for (const name of ['enabled', 'host', 'port', 'user', 'password', 'discovery', 'fast_pm', 'error', 'forget']) {
        if (!saved && name === 'forget') continue;
        elements[name] = Object.assign(new EventTarget(), {
            form, parentElement: {previousElementSibling: {textContent: name}},
            setAttribute() {}, focus() { focused = name; },
            checked: false, value: '', defaultValue: ''
        });
    }
    const {enabled, host, user, port, discovery} = elements;
    enabled.checked = discovery.checked = saved;
    host.defaultValue = host.value = saved ? '192.168.1.2' : '';
    user.defaultValue = user.value = saved ? 'sensor' : '';
    port.defaultValue = port.value = '1883';
    const links = [0, 1].map(n => ({click() { tab = n; }}));
    const document = Object.assign(new EventTarget(), {
        getElementById: id => elements[id.slice(5)],
        getElementsByClassName: () => links,
        querySelectorAll: () => links
    });
    script.runInNewContext({window: new EventTarget(), document});
    function submit(invalidField) {
        focused = undefined;
        const accepted = form.dispatchEvent(new Event('submit', {cancelable: true}));
        assert.equal(accepted, !invalidField);
        if (invalidField) {
            assert.equal(focused, invalidField);
            assert.equal(tab, 1);
            assert.ok(elements.error.textContent);
        }
    }
    function toggle() {
        enabled.checked = !enabled.checked;
        enabled.dispatchEvent(new Event('change'));
    }
    return {...elements, submit, toggle};
}

const fresh = panel(false);
assert.equal(fresh.discovery.disabled, true);
assert.equal(fresh.fast_pm.disabled, true);
assert.equal(fresh.host.disabled, true);
fresh.submit();
fresh.toggle();
assert.equal(fresh.discovery.disabled, false);
assert.equal(fresh.fast_pm.disabled, false);
fresh.discovery.checked = true;
for (fresh.host.value of ['', '8.8.8.8', '10.0.0.300', '10.0.0.01', 'broker.local']) fresh.submit('host');
fresh.host.value = '172.16.0.2';
fresh.port.value = '65536';
fresh.submit('port');
fresh.port.value = '1883';
fresh.submit();
fresh.user.value = 'sensor';
fresh.submit('password');
fresh.password.value = 'fixture';
fresh.submit();

const existing = panel(true);
existing.fast_pm.checked = true;
existing.submit();
existing.toggle();
assert.equal(existing.discovery.disabled, true);
assert.equal(existing.discovery.checked, true);
assert.equal(existing.fast_pm.disabled, true);
assert.equal(existing.fast_pm.checked, true);
assert.equal(existing.forget.disabled, false);
existing.forget.checked = true;
existing.toggle();
assert.equal(existing.forget.checked, false);
assert.equal(existing.forget.disabled, true);
assert.equal(existing.fast_pm.disabled, false);
existing.submit();
existing.host.value = '192.168.1.3';
existing.submit('password');
console.log('MQTT form checks passed for new and existing configurations');
