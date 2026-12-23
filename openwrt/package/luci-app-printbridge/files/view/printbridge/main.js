'use strict';
'require view';

return view.extend({
	render: function() {
		var host = window.location.hostname || '192.168.1.1';
		var url = 'http://' + host + ':8080/';

		var page = E('div', { 'class': 'cbi-map' }, [
			E('h2', {}, 'PrintBridge'),
			E('div', { 'class': 'cbi-section' }, [
				E('div', {
					'style': 'font-size:48px;line-height:1;margin:8px 0 12px'
				}, '🖨'),
				E('p', {}, 'PrintBridge 打印服务运行在独立网页端口 8080。'),
				E('p', {}, [
					E('a', {
						'class': 'btn cbi-button cbi-button-action important',
						'href': url
					}, '打开 PrintBridge 打印页面')
				]),
				E('p', { 'class': 'cbi-value-description' },
					'如果页面没有自动跳转，请点击上方按钮。访问码在 /etc/printbridge/printbridge.conf 中配置。')
			])
		]);

		window.setTimeout(function() {
			window.location.replace(url);
		}, 100);

		return page;
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
