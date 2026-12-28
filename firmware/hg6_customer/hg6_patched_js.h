/* Patched copy of stock /html/javascript.js: null-guarded listeners. */
static const char JS_PATCHED[] PROGMEM = R"HTML(	function openConvertedGIF() {
	        window.open("https://drive.google.com/drive/folders/1KX5hykx_cPSfNTii-oAawr9OXN9szizV", "_blank");
	    }
	
	    function openConversionTool() {
	        window.open("https://drive.google.com/drive/folders/1kfawx8x7GTcZL8NVQciQRdZpN6FcyqHo", "_blank");
	    }
	
	    function openTutorial() {
	        window.open("https://www.youtube.com/watch?v=59qkFBpfyGk", "_blank");
	    }
	
	const gifList = document.getElementById("giflist");
		gifList.value="1";
		 function showMessage() {
			alert("wifi save ok,system will restart now");
		  }
		function restartESP() {
            fetch('/restart').then(() => {
                alert('system will restart now!');
            });
        }
	  function postData( data) {
		var xhttp = new XMLHttpRequest();
		xhttp.open("GET", "/led-state?getstate=" + data, true);
		xhttp.send();
	  }
	  function getLedState() {
		fetch('/led-state')
		  .then(res => res.json())
		  .then(data => {
			document.querySelector('#Celsius').checked = data.state;
			updateLedLabel(data.state);
		  });
	  }
	  function updateLedLabel(state) {
		const label = document.querySelector('#led-label');
		//label.textContent = `LED ${state ? 'ON' : 'OFF'}`;
	  }
	  getLedState();
	  (document.querySelector('#Celsius')||document.createElement('div')).addEventListener('change', event => {
		const newState = event.target.checked;
		//updateLedLabel(newState);
		postData(newState);
	  });
	  
		function sendfilecheck(filecheck,isChecked) {
		var xhttp = new XMLHttpRequest();
		var params = "/"+filecheck.id +"?getstate=" + (isChecked ? "1" : "0");
		xhttp.open("GET", params, true);
		xhttp.send();
		}
		function sendvalue(filecheck,isValue) {
		var xhttp = new XMLHttpRequest();
		var params = "/"+filecheck.id +"?getstate=" + isValue;
		xhttp.open("GET", params, true);
		xhttp.send();
		}
	    function posthourtimeData( data) {
	  	var xhttp = new XMLHttpRequest();
	  	xhttp.open("GET", "/hourtime-state?getstate=" + data, true);
	  	xhttp.send();
	    }
	(document.querySelector('#hourtime-switch')||document.createElement('div')).addEventListener('change', event => {
			const newState = event.target.checked;
			//updateLedLabel(newState);
			posthourtimeData(newState);
	});	  
	    function postMileData( data) {
	  	var xhttp = new XMLHttpRequest();
	  	xhttp.open("GET", "/Mile-state?getstate=" + data, true);
	  	xhttp.send();
	    }
	(document.querySelector('#Mile-switch')||document.createElement('div')).addEventListener('change', event => {
			const newState = event.target.checked;
			//updateLedLabel(newState);
			postMileData(newState);
	});	 	
		function posttimeZoneOffset(state, offset) {
		  var xhttp = new XMLHttpRequest();
		  var url = '/post-timezone-offset?state=' + state;
		  if (offset !== undefined) {
			url += '&offset=' + offset;
		  }
		  xhttp.open('GET', url, true);
		 xhttp.send();
		}
		(document.querySelector('#sync-with-phone')||document.createElement('div')).addEventListener('change', event => {
			const newState = event.target.checked;

			  var localTime = 0-new Date().getTimezoneOffset();
			  //var timeZoneOffset = Math.floor(localTime / 1000);
			  posttimeZoneOffset(newState, localTime);

		});	
	(document.querySelector('#keysound')||document.createElement('div')).addEventListener('change', event => {
			var xhttp = new XMLHttpRequest();
			var params = "/keysound?getstate=" + (event.target.checked ? "1" : "0");
			xhttp.open("GET", params, true);
			xhttp.send();
		
	});	 	
			
	function showCity() {
      var cityInput = document.getElementById("cityInput");
      var cityValue = cityInput.value;
      var cityDisplay = document.getElementById("cityDisplay");
      if (cityDisplay) cityDisplay.innerHTML = cityValue;
    }
   function ssidChange() { var n = document.getElementById('new_ssid'), s = document.getElementById('ssid'); if (n && s) n.value = s.value; }
   function refreshList() {
     var xhr = new XMLHttpRequest();
     xhr.onreadystatechange = function() {
       if (this.readyState === 4 && this.status === 200) {
         var select = document.getElementById("wifi_list");
         if (select) select.innerHTML = this.responseText;
       }
     };
     xhr.open("GET", "/scanwifi", true);
     xhr.send();
   }
   function Connectfun() {
     var xhr = new XMLHttpRequest();
     xhr.open("GET", "/connect", true);
     xhr.send();
   }
   function selectWifi(ssid) {
     document.getElementById("ssid").value = ssid;
   }
  function updateLEDBrightness(value) {
	var xhttp = new XMLHttpRequest();
	xhttp.open("GET", "/updateLEDBrightness?ledBrightness=" + value, true);
	xhttp.send();
  }
  function Ws2812Brightness(value) {
  	var xhttp = new XMLHttpRequest();
  	xhttp.open("GET", "/Ws2812?ledBrightness=" + value, true);
  	xhttp.send();
  }
  function Ws2812Speed(value) {
  	var xhttp = new XMLHttpRequest();
  	xhttp.open("GET", "/Ws2812Speed?speed=" + value, true);
  	xhttp.send();
  }
	const select = document.getElementById("giflist");
	  select.addEventListener("change", function() {
		const option = select.value;
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/save?option=" + option, true);
		xhr.send();
	  });
	const selectf = document.getElementById("timelist");
	if (selectf) {
	  selectf.addEventListener("change", function() {
		const option = selectf.value;
		const xhr = new XMLHttpRequest();
		xhr.open("GET", "/timeformat?option=" + option, true);
		xhr.send();
	  }); }
	var clickCounter = document.getElementById("clickCounter");
	var clickTimes = [];
	var currentIndex = 0;
	var button = document.getElementById("submitButton");
	clickCounter && clickCounter.addEventListener("click", function() {
	  var now = new Date().getTime();
	  clickTimes[currentIndex] = now;
	  currentIndex = (currentIndex + 1) % 10;
	  
	  if (clickTimes.length >= 10 && now - clickTimes[0] <= 3000) {
	    button.disabled = false;
	  }
	  
	  clickCounter.innerHTML = clickTimes.length;
	});
      function submitForm(filename,inputId) {
        var canvas = document.createElement("canvas");
        var ctx = canvas.getContext("2d");
        var fileInput = document.getElementById(inputId);
        var file = fileInput.files[0];
        var reader = new FileReader();
        reader.onload = function(event) {
          var img = new Image();
          img.onload = function() {
            var width = img.width;
            var height = img.height;
            canvas.width = 240;
            canvas.height = 240;
			if (width > height)
				ctx.drawImage(img,(img.width-img.height)/2,0,img.height,img.height, 0, 0, 240, 240);
			else 
				ctx.drawImage(img,0,(img.height-img.width)/2,img.width,img.width, 0, 0, 240, 240);
            var dataUrl = canvas.toDataURL("image/jpeg", 0.7);
            var blob = dataURItoBlob(dataUrl);
            var formData = new FormData();
            formData.append("imageFile", blob, filename);
            var xhr = new XMLHttpRequest();
            xhr.open("POST", "/upload");
            xhr.onload = function() {
              document.getElementById("status").innerHTML = "Upload successful!";
            };
            xhr.send(formData);
          };
          img.src = event.target.result;
        };
        reader.readAsDataURL(file);
      }
      function dataURItoBlob(dataURI) {
        var byteString = atob(dataURI.split(',')[1]);
        var mimeString = dataURI.split(',')[0].split(':')[1].split(';')[0]
        var ab = new ArrayBuffer(byteString.length);
        var ia = new Uint8Array(ab);
        for (var i = 0; i < byteString.length; i++) {
          ia[i] = byteString.charCodeAt(i);
        }
        return new Blob([ab], {type: mimeString});
      }
	  
	function submitForm(inputId) {
  var fileInput = document.getElementById(inputId);
  var file = fileInput.files[0];
  // Check if file size is greater than 1MB
  if (file.size > 1024 * 1024) {
    document.getElementById("status").innerHTML = "File is too large. Please select a file smaller than 1MB.";
    return;
  }
  // Create a new File object with the file name changed to "gif.jpg"
  var newFile = new File([file], "gif.jpg", { type: file.type });
  var formData = new FormData();
  formData.append("imageFile", newFile);
  var xhr = new XMLHttpRequest();
  xhr.open("POST", "/upload");
  xhr.onload = function() {
    document.getElementById("status").innerHTML = "Upload successful!";
  };
  xhr.send(formData);
}		
		let lastSentTime0 = 0;
		let lastSentTime1 = 0;
		let lastSentTime2 = 0;
		let lastSentTime3 = 0;
		const colorPicker0 = document.getElementById('colorPicker0');
		colorPicker0 && colorPicker0.addEventListener('input', sendColor0);
		function sendColor0() {
			const currentTime = new Date().getTime();
			 if (currentTime - lastSentTime0 > 200) {
				 lastSentTime0=currentTime;
			var color = colorPicker0.value;
			var r = parseInt(color.substr(1, 2), 16);
			var g = parseInt(color.substr(3, 2), 16);
			var b = parseInt(color.substr(5, 2), 16);
			var url = '/sendColor0?r=' + r + '&g=' + g + '&b=' + b+'&n=0';
			fetch(url, {
				method: 'GET'
			})
			.then(response => {
				console.log('Color sent successfully');
			})
			.catch(error => {
				console.error('Error sending color', error);
			});
			}
		}
		
		const colorPicker1 = document.getElementById('colorPicker1');
		colorPicker1 && colorPicker1.addEventListener('input', sendColor1);
		function sendColor1() {
			const currentTime = new Date().getTime();	
			 if (currentTime - lastSentTime1 > 200) {
			var color = colorPicker1.value;
			var r = parseInt(color.substr(1, 2), 16);
			var g = parseInt(color.substr(3, 2), 16);
			var b = parseInt(color.substr(5, 2), 16);
			var url = '/sendColor1?r=' + r + '&g=' + g + '&b=' + b+'&n=1';
			 lastSentTime1 = currentTime;
			fetch(url, {
				method: 'GET'
			})
			.then(response => {
				console.log('Color sent successfully');
			})
			.catch(error => {
				console.error('Error sending color', error);
			});
			}
		}
		const colorsecond2 = document.getElementById('colorsecond2');
		colorsecond2 && colorsecond2.addEventListener('input', sendColor2);
		function sendColor2() {
			const currentTime = new Date().getTime();
			 if (currentTime - lastSentTime2 > 200) {
				 lastSentTime2=currentTime;
			var color = colorsecond2.value;
			var r = parseInt(color.substr(1, 2), 16);
			var g = parseInt(color.substr(3, 2), 16);
			var b = parseInt(color.substr(5, 2), 16);
			var url = '/sendColor2?r=' + r + '&g=' + g + '&b=' + b+'&n=2';
			fetch(url, {
				method: 'GET'
			})
			.then(response => {
				console.log('Color sent successfully');
			})
			.catch(error => {
				console.error('Error sending color', error);
			});
			}
		}
		const colorsecond3 = document.getElementById('colorPicker');
		colorsecond3.addEventListener('input', sendColor3);
		function sendColor3() {
			const currentTime = new Date().getTime();
			 if (currentTime - lastSentTime3 > 200) {
				 lastSentTime3=currentTime;
			var color = colorsecond3.value;
			var r = parseInt(color.substr(1, 2), 16);
			var g = parseInt(color.substr(3, 2), 16);
			var b = parseInt(color.substr(5, 2), 16);
			var url = '/sendColor3?r=' + r + '&g=' + g + '&b=' + b+'&n=3';
			fetch(url, {
				method: 'GET'
			})
			.then(response => {
				console.log('Color sent successfully');
			})
			.catch(error => {
				console.error('Error sending color', error);
			});
			}
		}
		function setSelectedOption(value,inputid) {
            const selectElement = document.getElementById(inputid);
            if (selectElement) selectElement.value = value;
        }
		function updateCheckboxStatus(status,inputId) {
            const checkbox = document.getElementById(inputId);
            if (checkbox) checkbox.checked = status;
        }
		function updatetext(status,inputId) {
            const text = document.getElementById(inputId);
            if (text) text.value = status;
        }
		function updaterange(status,inputId) {
		    const range = document.getElementById(inputId);
		    if (range) range.value = status;
		}
		function fetchselece(num,inputid) {
			const xhr = new XMLHttpRequest();
			xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
			xhr.onreadystatechange = function() {
				if (xhr.readyState === XMLHttpRequest.DONE) {
					if (xhr.status === 200) {
						setSelectedOption(xhr.responseText,inputid);
					} else {
						console.error("Error fetching data from ESP8266");
					}
				}
			};
			xhr.send();
		}
		
        function fetchCheckboxStatus(num,inputId) {
            const xhr = new XMLHttpRequest();
            xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
            xhr.onreadystatechange = function() {
                if (xhr.readyState === XMLHttpRequest.DONE) {
                    if (xhr.status === 200) {
                        updateCheckboxStatus(xhr.responseText === "true",inputId);
                    } else {
                        console.error("Error fetching checkbox status from ESP8266");
                    }
                }
            };
            xhr.send();
        }
		
        function fetchtextStatus(num,inputId) {
            const xhr = new XMLHttpRequest();
            xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
            xhr.onreadystatechange = function() {
                if (xhr.readyState === XMLHttpRequest.DONE) {
                    if (xhr.status === 200) {
                        updatetext(xhr.responseText,inputId);
                    } else {
                        console.error("Error fetching checkbox status from ESP8266");
                    }
                }
            };
            xhr.send();
        }
		
        function fetrangStatus(num,inputId) {
            const xhr = new XMLHttpRequest();
            xhr.open("GET", "/home?num="+num, true); // Replace with your ESP8266 endpoint
            xhr.onreadystatechange = function() {
                if (xhr.readyState === XMLHttpRequest.DONE) {
                    if (xhr.status === 200) {
                        updaterange(xhr.responseText,inputId);
                    } else {
                        console.error("Error fetching checkbox status from ESP8266");
                    }
                }
            };
            xhr.send();
        }

	window.addEventListener("load", function() {
		setTimeout(() => {fetchselece(1,'themeselect');}, 0);
		setTimeout(() => {fetchCheckboxStatus(2,'Celsius');}, 1);
		setTimeout(() => {fetchCheckboxStatus(3,'hourtime-switch');}, 2);
		setTimeout(() => {fetchCheckboxStatus(4,'Mile-switch');}, 3);
		setTimeout(() => {fetchCheckboxStatus(5,'sync-with-phone');}, 4);
		setTimeout(() => {fetchselece(6,'giflist');}, 5);
		setTimeout(() => {fetchselece(7,'timelist');}, 6);
		setTimeout(() => {fetrangStatus(8,'ledBrightness');},7);	
		setTimeout(() => {fetchtextStatus(10,'cityInput');}, 8);	
		setTimeout(() => {fetchtextStatus(11,'new_ssid');}, 9);	
		setTimeout(() => {fetchtextStatus(12,'password');}, 10);	
		setTimeout(() => {fetchtextStatus(13,'deviceKey');}, 11);	
		setTimeout(() => {fetchtextStatus(14,'ntp');}, 12);	
		setTimeout(() => {fetchtextStatus(15,'openweathermapKey');}, 13);	
		setTimeout(() => {refreshList();}, 14);
		setTimeout(() => {fetchCheckboxStatus(16,'Nightmode');}, 15);
		setTimeout(() => {fetchselece(17,'starttime');}, 16);
		setTimeout(() => {fetchselece(18,'stoptime');}, 17);
		setTimeout(() => {fetrangStatus(19,'NightBrightness');}, 18);
		setTimeout(() => {fetchselece(20,'lightmode');}, 19);
		setTimeout(() => {fetrangStatus(21,'ws2812speed');},20);
		setTimeout(() => {fetchCheckboxStatus(22,'Alarmopen');}, 21);
		setTimeout(() => {fetchCheckboxStatus(23,'Repeat');}, 22);
		setTimeout(() => {fetchselece(24,'alarmhour');}, 23);
		setTimeout(() => {fetchselece(25,'alarmminute');}, 24);
		setTimeout(() => {fetchCheckboxStatus(26,'keysound');}, 25);
	});



		
		
		)HTML";
