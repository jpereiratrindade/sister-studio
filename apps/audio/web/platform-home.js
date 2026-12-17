'use strict';
for (const link of document.querySelectorAll('[data-platform]')) {
 if(link.dataset.platform==='voice') link.href=`https://${location.hostname}:18043/#home`;
 if(link.dataset.platform==='video') link.href=`http://${location.hostname}:18014/`;
}
